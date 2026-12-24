// transform_mesh() carries every attribute (doc/erhe/geometry.md).

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <cstring>
#include <string>

namespace {

[[nodiscard]] auto make_quarter_turn() -> GEO::mat4f // about +Y and a translation: +X to -Z
{
    return erhe::geometry::to_geo_mat4f(
        glm::mat4{
            glm::vec4{0.0f, 0.0f, -1.0f, 0.0f},
            glm::vec4{0.0f, 1.0f,  0.0f, 0.0f},
            glm::vec4{1.0f, 0.0f,  0.0f, 0.0f},
            glm::vec4{5.0f, 6.0f,  7.0f, 1.0f}
        }
    );
}

[[nodiscard]] auto make_mirror() -> GEO::mat4f
{
    return erhe::geometry::to_geo_mat4f(glm::mat4{glm::vec4{-1.0f, 0.0f, 0.0f, 0.0f}, glm::vec4{0.0f, 1.0f, 0.0f, 0.0f}, glm::vec4{0.0f, 0.0f, 1.0f, 0.0f}, glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}});
}

// A box with a custom attribute of each kind; "vertex_of_corner" names the corner's vertex.
void make_marked_box(GEO::Mesh& mesh)
{
    erhe::geometry::shapes::make_box(mesh, GEO::vec3f{1.0f, 2.0f, 3.0f}, GEO::vec3i{1, 1, 1}, 1.0f);
    GEO::Attribute<int>          slot            {mesh.facets       .attributes(), "slot"};
    GEO::Attribute<GEO::vec2f>   period          {mesh.facets       .attributes(), "period"};
    GEO::Attribute<float>        weight          {mesh.vertices     .attributes(), "weight"};
    GEO::Attribute<GEO::vec3f>   direction       {mesh.vertices     .attributes(), "direction"};
    GEO::Attribute<GEO::index_t> vertex_of_corner{mesh.facet_corners.attributes(), "vertex_of_corner"};
    for (const GEO::index_t facet : mesh.facets) {
        slot  [facet] = static_cast<int>(facet) - 2;
        period[facet] = GEO::vec2f{static_cast<float>(facet), 0.5f};
    }
    for (const GEO::index_t vertex : mesh.vertices) {
        weight   [vertex] = 0.5f * static_cast<float>(vertex);
        direction[vertex] = GEO::vec3f{1.0f, 0.0f, static_cast<float>(vertex)};
    }
    for (const GEO::index_t corner : mesh.facet_corners) {
        vertex_of_corner[corner] = mesh.facet_corners.vertex(corner);
    }
    erhe::geometry::Mesh_attributes attributes{mesh};
    for (const GEO::index_t vertex : mesh.vertices) {
        attributes.vertex_valency_edge_count.set(vertex, GEO::vec2i{static_cast<int>(vertex), 3});
        attributes.vertex_joint_indices_0   .set(vertex, GEO::vec4u{vertex, 1u, 2u, 3u});
    }
}

void expect_equal_attributes(const GEO::AttributesManager& a, const GEO::AttributesManager& b)
{
    GEO::vector<std::string> names;
    a.list_attribute_names(names);
    EXPECT_EQ(a.nb(), b.nb());
    for (const std::string& name : names) {
        const GEO::AttributeStore* const store_a = a.find_attribute_store(name);
        const GEO::AttributeStore* const store_b = b.find_attribute_store(name);
        ASSERT_NE(store_b, nullptr) << name;
        ASSERT_EQ(store_a->size(), store_b->size()) << name;
        const std::size_t byte_count = static_cast<std::size_t>(store_a->size()) * store_a->element_size() * store_a->dimension();
        EXPECT_TRUE((byte_count == 0) || (std::memcmp(store_a->data(), store_b->data(), byte_count) == 0)) << name;
    }
}

} // anonymous namespace

TEST(Transform_mesh, carries_every_attribute)
{
    GEO::Mesh source{3, true};
    make_marked_box(source);
    GEO::Mesh moved{3, true};
    erhe::geometry::transform_mesh(source, moved, make_quarter_turn());

    const GEO::Attribute<int>          slot            {moved.facets       .attributes(), "slot"};
    const GEO::Attribute<GEO::vec2f>   period          {moved.facets       .attributes(), "period"};
    const GEO::Attribute<float>        weight          {moved.vertices     .attributes(), "weight"};
    const GEO::Attribute<GEO::vec3f>   direction       {moved.vertices     .attributes(), "direction"};
    const GEO::Attribute<GEO::index_t> vertex_of_corner{moved.facet_corners.attributes(), "vertex_of_corner"};
    ASSERT_GT(moved.facets.nb(), 0u);
    for (const GEO::index_t facet : moved.facets) {
        EXPECT_EQ(slot[facet], static_cast<int>(facet) - 2);
        EXPECT_EQ(period[facet].x, static_cast<float>(facet));
        EXPECT_EQ(period[facet].y, 0.5f);
    }
    const erhe::geometry::Mesh_attributes source_attributes{source};
    const erhe::geometry::Mesh_attributes attributes       {moved};
    for (const GEO::index_t vertex : moved.vertices) {
        EXPECT_EQ(weight[vertex], 0.5f * static_cast<float>(vertex));
        EXPECT_EQ(direction[vertex].x, 1.0f); // a custom vector is copied, not transformed
        EXPECT_EQ(direction[vertex].z, static_cast<float>(vertex));
        EXPECT_EQ(attributes.vertex_valency_edge_count.get(vertex).x, static_cast<int>(vertex));
        EXPECT_EQ(attributes.vertex_joint_indices_0.get(vertex).x, vertex);
        const GEO::vec3f p = erhe::geometry::get_pointf(source.vertices, vertex);
        const GEO::vec3f q = erhe::geometry::get_pointf(moved.vertices,  vertex);
        EXPECT_FLOAT_EQ(q.x, 5.0f + p.z);
        EXPECT_FLOAT_EQ(q.y, 6.0f + p.y);
        EXPECT_FLOAT_EQ(q.z, 7.0f - p.x);
    }
    GEO::index_t normal_count = 0;
    for (const GEO::index_t corner : moved.facet_corners) {
        EXPECT_EQ(vertex_of_corner[corner], moved.facet_corners.vertex(corner));
        ASSERT_EQ(attributes.corner_normal.has(corner), source_attributes.corner_normal.has(corner));
        if (attributes.corner_normal.has(corner)) {
            const GEO::vec3f n = source_attributes.corner_normal.get(corner);
            const GEO::vec3f m = attributes       .corner_normal.get(corner);
            EXPECT_NEAR(m.x,  n.z, 1.0e-6f);
            EXPECT_NEAR(m.y,  n.y, 1.0e-6f);
            EXPECT_NEAR(m.z, -n.x, 1.0e-6f);
            ++normal_count;
        }
    }
    EXPECT_GT(normal_count, 0u);
}

// The source may be the destination: the same result, and nothing is copied.
TEST(Transform_mesh, in_place_gives_what_the_copy_gives)
{
    for (const GEO::mat4f& transform : {make_quarter_turn(), make_mirror(), erhe::geometry::to_geo_mat4f(glm::mat4{1.0f})}) {
        GEO::Mesh source{3, true};
        make_marked_box(source);
        GEO::Mesh copy{3, true};
        erhe::geometry::transform_mesh(source, copy, transform);
        erhe::geometry::transform_mesh(source, transform);
        expect_equal_attributes(source.vertices     .attributes(), copy.vertices     .attributes());
        expect_equal_attributes(source.facets       .attributes(), copy.facets       .attributes());
        expect_equal_attributes(source.facet_corners.attributes(), copy.facet_corners.attributes());
        expect_equal_attributes(source.edges        .attributes(), copy.edges        .attributes());
        for (const GEO::index_t corner : source.facet_corners) {
            EXPECT_EQ(source.facet_corners.vertex(corner), copy.facet_corners.vertex(corner));
        }
    }
}

// A reflection reverses the corners of each facet; a corner's attributes stay with its vertex.
TEST(Transform_mesh, reflection_keeps_corner_attributes_with_their_vertices)
{
    GEO::Mesh source{3, true};
    make_marked_box(source);
    GEO::Mesh mirrored{3, true};
    erhe::geometry::transform_mesh(source, mirrored, make_mirror());
    const GEO::Attribute<GEO::index_t> vertex_of_corner{mirrored.facet_corners.attributes(), "vertex_of_corner"};
    for (const GEO::index_t corner : mirrored.facet_corners) {
        EXPECT_EQ(vertex_of_corner[corner], mirrored.facet_corners.vertex(corner));
    }
    EXPECT_NE(mirrored.facets.vertex(0, 0), source.facets.vertex(0, 0));
}
