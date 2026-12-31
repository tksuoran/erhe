#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <vector>

using erhe::geometry::Geometry;
using erhe::geometry::Mesh_report;
using erhe::geometry::Mesh_report_scratch;
using erhe::geometry::compute_mesh_report;

namespace {

using Quad = std::array<GEO::index_t, 4>;

// Vertex bit 0 is x, bit 1 y, bit 2 z; the facets face out.
constexpr std::array<Quad, 6> box_facets{{
    Quad{1, 3, 7, 5}, Quad{2, 6, 7, 3}, Quad{4, 5, 7, 6}, Quad{0, 4, 6, 2}, Quad{0, 1, 5, 4}, Quad{0, 2, 3, 1}
}};

class Builder
{
public:
    auto add_vertex(const float x, const float y, const float z) -> GEO::index_t
    {
        GEO::Mesh&         mesh   = geometry->get_mesh();
        const GEO::index_t vertex = mesh.vertices.create_vertex();
        erhe::geometry::set_pointf(mesh.vertices, vertex, GEO::vec3f{x, y, z});
        return vertex;
    }
    void add_quad(const Quad& quad)
    {
        geometry->get_mesh().facets.create_quad(quad[0], quad[1], quad[2], quad[3]);
    }
    // A box [at, at + size]; `shared` gives the vertex of a corner that another box has already.
    auto add_box(
        const std::array<float, 3> at,
        const float                size,
        const std::array<GEO::index_t, 8>& shared      = no_vertices(),
        const std::size_t                  facet_count = 6,
        const bool                         is_inward   = false
    ) -> std::array<GEO::index_t, 8>
    {
        std::array<GEO::index_t, 8> vertices{};
        for (GEO::index_t i = 0; i < 8; ++i) {
            vertices[i] = (shared[i] != GEO::NO_INDEX)
                ? shared[i]
                : add_vertex(at[0] + (((i & 1) != 0) ? size : 0.0f), at[1] + (((i & 2) != 0) ? size : 0.0f), at[2] + (((i & 4) != 0) ? size : 0.0f));
        }
        for (std::size_t f = 0; f < facet_count; ++f) {
            const Quad& q = box_facets[f];
            add_quad(
                is_inward
                    ? Quad{vertices[q[3]], vertices[q[2]], vertices[q[1]], vertices[q[0]]}
                    : Quad{vertices[q[0]], vertices[q[1]], vertices[q[2]], vertices[q[3]]}
            );
        }
        return vertices;
    }
    static auto no_vertices() -> std::array<GEO::index_t, 8>
    {
        std::array<GEO::index_t, 8> result{};
        result.fill(GEO::NO_INDEX);
        return result;
    }

    std::unique_ptr<Geometry> geometry{std::make_unique<Geometry>("mesh report test")};
};

auto report_of(const Geometry& geometry) -> Mesh_report
{
    Mesh_report_scratch scratch;
    Mesh_report         report;
    compute_mesh_report(geometry, scratch, report);
    return report;
}

} // anonymous namespace

TEST(Mesh_report, box_is_closed_of_genus_0)
{
    Builder builder;
    builder.add_box({0.0f, 0.0f, 0.0f}, 2.0f);
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_TRUE(report.closed);
    EXPECT_EQ(report.boundary_edge_count, 0u);
    EXPECT_EQ(report.non_manifold_edge_count, 0u);
    EXPECT_EQ(report.inconsistent_edge_count, 0u);
    EXPECT_EQ(report.facet_without_area_count, 0u);
    ASSERT_EQ(report.components.size(), 1u);
    EXPECT_EQ(report.components[0].vertex_count, 8u);
    EXPECT_EQ(report.components[0].edge_count, 12u);
    EXPECT_EQ(report.genus, 0);
    EXPECT_EQ(report.volume, 8.0);
    EXPECT_EQ(report.area, 24.0);
    EXPECT_EQ(report.bounds_min, glm::vec3{0.0f});
    EXPECT_EQ(report.bounds_max, glm::vec3{2.0f});
}

TEST(Mesh_report, torus_has_genus_1)
{
    Geometry geometry{"torus"};
    erhe::geometry::shapes::make_torus(geometry.get_mesh(), 1.0f, 0.25f, 16, 8);
    const Mesh_report report = report_of(geometry);
    EXPECT_TRUE(report.closed);
    EXPECT_EQ(report.components.size(), 1u);
    EXPECT_EQ(report.genus, 1);
    ASSERT_TRUE(report.volume.has_value());
    EXPECT_GT(report.volume.value(), 0.0);
}

TEST(Mesh_report, box_without_a_face_is_open)
{
    Builder builder;
    builder.add_box({0.0f, 0.0f, 0.0f}, 1.0f, Builder::no_vertices(), 5);
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_FALSE(report.closed);
    EXPECT_EQ(report.boundary_edge_count, 4u);
    EXPECT_EQ(report.non_manifold_edge_count, 0u);
    ASSERT_EQ(report.components.size(), 1u);
    EXPECT_FALSE(report.components[0].closed);
    EXPECT_FALSE(report.components[0].genus.has_value());
    EXPECT_FALSE(report.genus.has_value());
    EXPECT_FALSE(report.volume.has_value());
}

TEST(Mesh_report, boxes_sharing_an_edge_are_non_manifold)
{
    Builder builder;
    const std::array<GEO::index_t, 8> first = builder.add_box({0.0f, 0.0f, 0.0f}, 1.0f);
    std::array<GEO::index_t, 8> shared = Builder::no_vertices();
    shared[0] = first[3]; // the edge along z at x = 1, y = 1
    shared[4] = first[7];
    builder.add_box({1.0f, 1.0f, 0.0f}, 1.0f, shared);
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_FALSE(report.closed);
    EXPECT_EQ(report.non_manifold_edge_count, 1u);
    EXPECT_EQ(report.boundary_edge_count, 0u);
    ASSERT_EQ(report.components.size(), 2u);
    EXPECT_FALSE(report.components[0].closed);
    EXPECT_FALSE(report.components[1].closed);
}

TEST(Mesh_report, disjoint_boxes_are_two_components)
{
    Builder builder;
    builder.add_box({0.0f, 0.0f, 0.0f}, 1.0f);
    builder.add_box({3.0f, 0.0f, 0.0f}, 1.0f);
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_TRUE(report.closed);
    ASSERT_EQ(report.components.size(), 2u);
    EXPECT_EQ(report.components[0].genus, 0);
    EXPECT_EQ(report.components[1].genus, 0);
    EXPECT_EQ(report.genus, 0);
    EXPECT_EQ(report.volume, 2.0);
}

TEST(Mesh_report, boxes_sharing_a_vertex_stay_closed)
{
    Builder builder;
    const std::array<GEO::index_t, 8> first = builder.add_box({0.0f, 0.0f, 0.0f}, 1.0f);
    std::array<GEO::index_t, 8> shared = Builder::no_vertices();
    shared[0] = first[7];
    builder.add_box({1.0f, 1.0f, 1.0f}, 1.0f, shared);
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_TRUE(report.closed);
    ASSERT_EQ(report.components.size(), 2u);
    for (const erhe::geometry::Mesh_report_component& component : report.components) {
        EXPECT_EQ(component.vertex_count, 8u);
        EXPECT_EQ(component.genus, 0);
    }
}

TEST(Mesh_report, a_flipped_facet_is_inconsistently_oriented)
{
    Builder builder;
    const std::array<GEO::index_t, 8> v = builder.add_box({0.0f, 0.0f, 0.0f}, 1.0f, Builder::no_vertices(), 5);
    const Quad& q = box_facets[5];
    builder.add_quad(Quad{v[q[3]], v[q[2]], v[q[1]], v[q[0]]});
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_FALSE(report.closed);
    EXPECT_EQ(report.inconsistent_edge_count, 4u);
    EXPECT_EQ(report.boundary_edge_count, 0u);
    ASSERT_EQ(report.components.size(), 1u);
    EXPECT_EQ(report.components[0].vertex_count, 8u);
    EXPECT_FALSE(report.components[0].closed);
}

TEST(Mesh_report, an_inward_box_has_a_negative_volume)
{
    Builder builder;
    builder.add_box({0.0f, 0.0f, 0.0f}, 2.0f, Builder::no_vertices(), 6, true);
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_TRUE(report.closed);
    EXPECT_EQ(report.volume, -8.0);
}

TEST(Mesh_report, a_facet_without_area_is_counted)
{
    Builder builder;
    const GEO::index_t a = builder.add_vertex(0.0f, 0.0f, 0.0f);
    const GEO::index_t b = builder.add_vertex(1.0f, 1.0f, 1.0f);
    const GEO::index_t c = builder.add_vertex(2.0f, 2.0f, 2.0f);
    builder.geometry->get_mesh().facets.create_triangle(a, b, c);
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_EQ(report.facet_without_area_count, 1u);
    EXPECT_EQ(report.area, 0.0);
}

TEST(Mesh_report, an_empty_mesh_is_not_closed)
{
    const Geometry geometry{"empty"};
    const Mesh_report report = report_of(geometry);
    EXPECT_FALSE(report.closed);
    EXPECT_EQ(report.facet_count, 0u);
    EXPECT_EQ(report.boundary_edge_count, 0u);
    EXPECT_EQ(report.non_manifold_edge_count, 0u);
    EXPECT_TRUE(report.components.empty());
    EXPECT_FALSE(report.genus.has_value());
    EXPECT_FALSE(report.volume.has_value());
}

TEST(Mesh_report, reused_scratch_gives_the_same_report)
{
    Builder open_box;
    open_box.add_box({0.0f, 0.0f, 0.0f}, 1.0f, Builder::no_vertices(), 5);
    Builder two_boxes;
    two_boxes.add_box({0.0f, 0.0f, 0.0f}, 1.0f);
    two_boxes.add_box({3.0f, 0.0f, 0.0f}, 1.0f);
    Mesh_report_scratch scratch;
    Mesh_report         report;
    compute_mesh_report(*two_boxes.geometry, scratch, report);
    compute_mesh_report(*open_box.geometry, scratch, report);
    EXPECT_EQ(report.boundary_edge_count, 4u);
    EXPECT_EQ(report.components.size(), 1u);
    compute_mesh_report(*two_boxes.geometry, scratch, report);
    EXPECT_TRUE(report.closed);
    EXPECT_EQ(report.components.size(), 2u);
    EXPECT_EQ(report.volume, 2.0);
}

TEST(Mesh_report, a_box_far_from_the_origin_keeps_its_volume)
{
    Builder builder;
    builder.add_box({100000.0f, -100000.0f, 100000.0f}, 2.0f);
    const Mesh_report report = report_of(*builder.geometry);
    EXPECT_EQ(report.volume, 8.0);
    EXPECT_EQ(report.area, 24.0);
}
