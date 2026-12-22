// Geometry::merge_with_transform() (doc/erhe/geometry.md).

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <cstdint>

namespace {

using erhe::geometry::Geometry;
using erhe::geometry::Mesh_attributes;

constexpr uint64_t c_connectivity_flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges;

// A box with every kind of attribute a transform changes, connectivity, a sharp edge and custom attributes.
void make_box(Geometry& geometry)
{
    erhe::geometry::shapes::make_box(geometry.get_mesh(), GEO::vec3f{1.0f, 2.0f, 3.0f}, GEO::vec3i{1, 2, 1}, 1.0f);
    geometry.process(
        {
            .flags =
                c_connectivity_flags                                         |
                Geometry::process_flag_compute_facet_centroids               |
                Geometry::process_flag_compute_smooth_vertex_normals         |
                Geometry::process_flag_generate_tangents
        }
    );
    GEO::Mesh&       mesh       = geometry.get_mesh();
    Mesh_attributes& attributes = geometry.get_attributes();
    erhe::geometry::compute_facet_normals(mesh, attributes);
    attributes.edge_sharpness.set(1, 2.0f);
    for (const GEO::index_t vertex : mesh.vertices) {
        attributes.vertex_wind_branch_origin.set(vertex, GEO::vec4f{1.0f, 2.0f, 3.0f, 0.25f});
        attributes.vertex_wind_branch_axis  .set(vertex, GEO::vec4f{0.0f, 1.0f, 0.0f, 0.75f});
    }
    GEO::Attribute<int>        vertex_of_corner{mesh.facet_corners.attributes(), "vertex_of_corner"};
    GEO::Attribute<GEO::vec2f> period          {mesh.facets       .attributes(), "period"};
    for (const GEO::index_t corner : mesh.facet_corners) {
        vertex_of_corner[corner] = static_cast<int>(mesh.facet_corners.vertex(corner));
    }
    for (const GEO::index_t facet : mesh.facets) {
        period[facet] = GEO::vec2f{static_cast<float>(facet), 0.5f};
    }
}

} // anonymous namespace

// Elements that were there before the attribute hold zeros.
TEST(Merge_with_transform, a_custom_attribute_of_the_source_alone_is_merged)
{
    Geometry plain;
    erhe::geometry::shapes::make_box(plain.get_mesh(), GEO::vec3f{1.0f, 1.0f, 1.0f}, GEO::vec3i{1, 1, 1}, 1.0f);
    Geometry box;
    make_box(box);
    Geometry merged;
    merged.merge_with_transform(plain, erhe::geometry::to_geo_mat4f(glm::mat4{1.0f}));
    merged.merge_with_transform(box,   erhe::geometry::to_geo_mat4f(glm::mat4{1.0f}));
    const GEO::index_t               base = plain.get_mesh().facets.nb();
    const GEO::Attribute<GEO::vec2f> period{merged.get_mesh().facets.attributes(), "period"};
    for (GEO::index_t facet = 0; facet < base; ++facet) {
        EXPECT_EQ(period[facet].y, 0.0f);
    }
    for (const GEO::index_t facet : box.get_mesh().facets) {
        EXPECT_EQ(period[base + facet].x, static_cast<float>(facet));
        EXPECT_EQ(period[base + facet].y, 0.5f);
    }
}
