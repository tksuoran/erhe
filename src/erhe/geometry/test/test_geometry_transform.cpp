// Geometry::merge_with_transform() and copy_with_transform() (doc/erhe/geometry.md).

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/conway/dual.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace {

using erhe::geometry::Geometry;
using erhe::geometry::Mesh_attributes;

class Named_transform
{
public:
    const char* name;
    glm::mat4   matrix;
};

[[nodiscard]] auto make_transforms() -> std::vector<Named_transform>
{
    const glm::mat4 turn  = glm::rotate(glm::translate(glm::mat4{1.0f}, glm::vec3{5.0f, 6.0f, 7.0f}), 0.7f, glm::normalize(glm::vec3{1.0f, 2.0f, 3.0f}));
    const glm::mat4 lean  = glm::rotate(glm::mat4{1.0f}, 0.5f, glm::normalize(glm::vec3{1.0f, 0.0f, 1.0f}));
    return {
        {"identity",          glm::mat4{1.0f}},
        {"turn",              turn},
        {"non-uniform scale", glm::scale(turn, glm::vec3{1.0f, 3.0f, 0.5f}) * lean},
        {"mirror",            glm::scale(glm::mat4{1.0f}, glm::vec3{-1.0f, 1.0f, 1.0f})},
        {"turned mirror",     glm::scale(turn, glm::vec3{1.0f, -2.0f, 0.5f}) * lean}
    };
}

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

// The elements of merged from base on hold the bytes expected holds.
void expect_attributes_at(const GEO::AttributesManager& merged, const GEO::index_t base, const GEO::AttributesManager& expected)
{
    GEO::vector<std::string> names;
    expected.list_attribute_names(names);
    for (const std::string& name : names) {
        const GEO::AttributeStore* const store          = merged  .find_attribute_store(name);
        const GEO::AttributeStore* const expected_store = expected.find_attribute_store(name);
        ASSERT_NE(store, nullptr) << name;
        ASSERT_GE(store->size(), base + expected_store->size()) << name;
        const std::size_t item_size = expected_store->element_size() * expected_store->dimension();
        const std::byte*  data      = static_cast<const std::byte*>(store->data()) + (base * item_size);
        EXPECT_EQ(std::memcmp(data, expected_store->data(), expected_store->size() * item_size), 0) << name;
    }
}

[[nodiscard]] auto to_vector(const std::span<const GEO::index_t> span) -> std::vector<GEO::index_t>
{
    return std::vector<GEO::index_t>{span.begin(), span.end()};
}

// The tables are those a rebuild from the mesh gives, the edges keeping their numbers.
void expect_connectivity_of_mesh(const Geometry& geometry)
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    ASSERT_TRUE(geometry.has_connectivity());
    ASSERT_TRUE(geometry.has_edge_connectivity());
    GEO::mat4f identity;
    identity.load_identity();
    Geometry rebuilt;
    rebuilt.copy_with_transform(geometry, identity);
    rebuilt.update_connectivity();
    ASSERT_TRUE(rebuilt.restore_edge_connectivity());
    std::size_t wrong_count = 0;
    for (const GEO::index_t vertex : mesh.vertices) {
        for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
            wrong_count += (mesh.facet_corners.vertex(corner) != vertex) ? 1 : 0;
        }
        EXPECT_EQ(to_vector(geometry.get_vertex_corners(vertex)), to_vector(rebuilt.get_vertex_corners(vertex)));
        EXPECT_EQ(to_vector(geometry.get_vertex_edges  (vertex)), to_vector(rebuilt.get_vertex_edges  (vertex)));
    }
    EXPECT_EQ(wrong_count, std::size_t{0}) << "of " << mesh.facet_corners.nb() << " vertex-corner entries";
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            EXPECT_EQ(geometry.get_corner_facet(corner), facet);
            const GEO::index_t a    = mesh.facet_corners.vertex(corner);
            const GEO::index_t b    = mesh.facet_corners.vertex(mesh.facets.next_corner_around_facet(facet, corner));
            const GEO::index_t edge = geometry.get_corner_edge(corner);
            EXPECT_EQ(std::min(mesh.edges.vertex(edge, 0), mesh.edges.vertex(edge, 1)), std::min(a, b));
            EXPECT_EQ(std::max(mesh.edges.vertex(edge, 0), mesh.edges.vertex(edge, 1)), std::max(a, b));
        }
    }
    for (const GEO::index_t edge : mesh.edges) {
        EXPECT_EQ(to_vector(geometry.get_edge_facets(edge)), to_vector(rebuilt.get_edge_facets(edge)));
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

TEST(Merge_with_transform, appends_what_a_transformed_copy_holds)
{
    Geometry box;
    make_box(box);
    const GEO::Mesh& box_mesh = box.get_mesh();
    for (const Named_transform& entry : make_transforms()) {
        SCOPED_TRACE(entry.name);
        const GEO::mat4f transform = erhe::geometry::to_geo_mat4f(entry.matrix);
        Geometry expected;
        expected.copy_with_transform(box, transform);
        Geometry merged;
        merged.merge_with_transform(box, erhe::geometry::to_geo_mat4f(glm::mat4{1.0f}));
        merged.merge_with_transform(box, transform);

        const GEO::Mesh& mesh          = merged.get_mesh();
        const GEO::Mesh& expected_mesh = expected.get_mesh();
        ASSERT_EQ(mesh.facets.nb(), 2 * box_mesh.facets.nb());
        // What was there before the merge stays.
        expect_attributes_at(mesh.vertices     .attributes(), 0, box_mesh.vertices     .attributes());
        expect_attributes_at(mesh.facets       .attributes(), 0, box_mesh.facets       .attributes());
        expect_attributes_at(mesh.facet_corners.attributes(), 0, box_mesh.facet_corners.attributes());
        expect_attributes_at(mesh.edges        .attributes(), 0, box_mesh.edges        .attributes());
        expect_attributes_at(mesh.vertices     .attributes(), box_mesh.vertices     .nb(), expected_mesh.vertices     .attributes());
        expect_attributes_at(mesh.facets       .attributes(), box_mesh.facets       .nb(), expected_mesh.facets       .attributes());
        expect_attributes_at(mesh.facet_corners.attributes(), box_mesh.facet_corners.nb(), expected_mesh.facet_corners.attributes());
        expect_attributes_at(mesh.edges        .attributes(), box_mesh.edges        .nb(), expected_mesh.edges        .attributes());
        for (const GEO::index_t corner : box_mesh.facet_corners) {
            EXPECT_EQ(mesh.facet_corners.vertex(corner), box_mesh.facet_corners.vertex(corner));
            EXPECT_EQ(mesh.facet_corners.vertex(box_mesh.facet_corners.nb() + corner), box_mesh.vertices.nb() + expected_mesh.facet_corners.vertex(corner));
        }
        // The facets of a closed box are all connected, each to one of the same box.
        for (const GEO::index_t facet : mesh.facets) {
            for (const GEO::index_t corner : mesh.facets.corners(facet)) {
                const GEO::index_t adjacent = mesh.facet_corners.adjacent_facet(corner);
                ASSERT_NE(adjacent, GEO::NO_FACET);
                EXPECT_EQ(adjacent < box_mesh.facets.nb(), facet < box_mesh.facets.nb());
            }
        }
    }
}

// Read from the merged positions and winding alone, so the shared transform code cannot agree with itself.
TEST(Merge_with_transform, normals_and_tangents_fit_the_merged_facets)
{
    Geometry box;
    make_box(box);
    for (const Named_transform& entry : make_transforms()) {
        SCOPED_TRACE(entry.name);
        Geometry merged;
        merged.merge_with_transform(box, erhe::geometry::to_geo_mat4f(entry.matrix));
        const GEO::Mesh&       mesh       = merged.get_mesh();
        const Mesh_attributes& attributes = merged.get_attributes();
        const glm::vec3        center     = glm::vec3{entry.matrix * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};
        for (const GEO::index_t facet : mesh.facets) {
            const GEO::vec3f normal = GEO::normalize(erhe::geometry::mesh_facet_normalf(mesh, facet));
            EXPECT_GT(glm::dot(erhe::geometry::to_glm_vec3(normal), erhe::geometry::to_glm_vec3(erhe::geometry::mesh_facet_centerf(mesh, facet)) - center), 0.0f) << "a facet winds inward";
            EXPECT_GT(GEO::dot(attributes.facet_normal.get(facet), normal), 0.9999f);
            for (const GEO::index_t corner : mesh.facets.corners(facet)) {
                EXPECT_GT(GEO::dot(attributes.corner_normal.get(corner), normal), 0.9999f);
                const GEO::vec4f tangent4  = attributes.corner_tangent.get(corner);
                const GEO::vec3f tangent   = GEO::vec3f{tangent4.x, tangent4.y, tangent4.z};
                const GEO::vec3f bitangent = attributes.corner_bitangent.get(corner);
                EXPECT_NEAR(GEO::dot(tangent, normal), 0.0f, 1.0e-4f);
                EXPECT_GT(GEO::dot(tangent4.w * GEO::cross(normal, tangent), bitangent), 0.0f) << "the tangent sign";
            }
        }
    }
}

TEST(Copy_with_transform, connectivity_is_that_of_the_result)
{
    Geometry box;
    make_box(box);
    for (const Named_transform& entry : make_transforms()) {
        SCOPED_TRACE(entry.name);
        const GEO::mat4f transform = erhe::geometry::to_geo_mat4f(entry.matrix);
        Geometry copy;
        copy.copy_with_transform(box, transform);
        expect_connectivity_of_mesh(copy);
        EXPECT_EQ(copy.get_attributes().edge_sharpness.get(1), 2.0f);

        Geometry in_place;
        make_box(in_place);
        in_place.copy_with_transform(in_place, transform);
        expect_connectivity_of_mesh(in_place);

        Geometry by_function;
        make_box(by_function);
        erhe::geometry::transform(by_function, by_function, transform);
        expect_connectivity_of_mesh(by_function);
    }
}

TEST(Copy_with_transform, a_source_without_connectivity_gives_none)
{
    Geometry box;
    erhe::geometry::shapes::make_box(box.get_mesh(), GEO::vec3f{1.0f, 2.0f, 3.0f}, GEO::vec3i{1, 1, 1}, 1.0f);
    Geometry copy;
    copy.copy_with_transform(box, erhe::geometry::to_geo_mat4f(glm::scale(glm::mat4{1.0f}, glm::vec3{-1.0f, 1.0f, 1.0f})));
    EXPECT_FALSE(copy.has_connectivity());
    EXPECT_FALSE(copy.has_edge_connectivity());
}

// The next operation reads the tables: the dual, whose facets are the vertex fans, still winds outward.
TEST(Copy_with_transform, the_dual_of_a_mirrored_copy_winds_outward)
{
    Geometry box;
    erhe::geometry::shapes::make_box(box.get_mesh(), GEO::vec3f{1.0f, 2.0f, 3.0f}, GEO::vec3i{1, 1, 1}, 1.0f);
    box.process({.flags = c_connectivity_flags | Geometry::process_flag_compute_facet_centroids});
    Geometry mirrored;
    mirrored.copy_with_transform(box, erhe::geometry::to_geo_mat4f(glm::scale(glm::mat4{1.0f}, glm::vec3{-1.0f, 1.0f, 1.0f})));
    Geometry result;
    erhe::geometry::operation::dual(mirrored, result);
    ASSERT_GT(result.get_mesh().facets.nb(), 0u);
    for (const GEO::index_t facet : result.get_mesh().facets) {
        EXPECT_GT(GEO::dot(erhe::geometry::mesh_facet_normalf(result.get_mesh(), facet), erhe::geometry::mesh_facet_centerf(result.get_mesh(), facet)), 0.0f);
    }
}
