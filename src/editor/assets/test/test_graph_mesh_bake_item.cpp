#include "geometry_graph/graph_mesh_bake_item.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_serialization.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstring>

namespace {

using editor::Graph_mesh_bake_geometry;
using editor::Graph_mesh_bake_item;
using erhe::geometry::Geometry;
using erhe::geometry::Geometry_flat_data;

auto make_quad() -> std::shared_ptr<Geometry>
{
    const std::shared_ptr<Geometry> geometry = std::make_shared<Geometry>("cache quad");
    Geometry_flat_data data;
    data.vertex_count = 4;
    data.facet_count = 1;
    data.corner_count = 4;
    data.edge_count = 4;
    data.positions = {-0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    data.facet_vertex_counts = {4};
    data.facet_vertex_indices = {0, 1, 2, 3};
    data.edge_vertex_indices = {0, 1, 1, 2, 2, 3, 3, 0};
    EXPECT_TRUE(erhe::geometry::geometry_from_flat_data(data, *geometry));
    geometry->get_attributes().corner_texcoord_0.set(2, GEO::vec2f{0.25f, 0.75f});
    geometry->get_attributes().edge_sharpness.set(1, 0.625f);
    return geometry;
}

TEST(Graph_mesh_bake_item_test, preserves_polygon_rings_edges_and_attribute_bits)
{
    const Graph_mesh_bake_geometry bake{.geometry = make_quad(), .ghost_geometry = make_quad(), .normal_style = erhe::primitive::Normal_style::corner_normals};
    const std::optional<Graph_mesh_bake_item> encoded = editor::encode_graph_mesh_bake(bake);
    ASSERT_TRUE(encoded.has_value());
    const std::optional<Graph_mesh_bake_geometry> decoded = editor::decode_graph_mesh_bake(encoded->meta, encoded->payload);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->normal_style,       erhe::primitive::Normal_style::corner_normals);
    EXPECT_EQ(decoded->ghost_normal_style, erhe::primitive::Normal_style::point_normals);
    for (const std::shared_ptr<Geometry>& result : {decoded->geometry, decoded->ghost_geometry}) {
        ASSERT_TRUE(result);
        EXPECT_EQ(result->get_name(), "cache quad");
        const Geometry_flat_data flat = erhe::geometry::geometry_to_flat_data(*result);
        EXPECT_EQ(flat.facet_vertex_counts, std::vector<std::uint32_t>{4});
        EXPECT_EQ(flat.facet_vertex_indices, (std::vector<std::uint32_t>{0, 1, 2, 3}));
        EXPECT_EQ(flat.edge_vertex_indices, (std::vector<std::uint32_t>{0, 1, 1, 2, 2, 3, 3, 0}));
        EXPECT_TRUE(std::signbit(flat.positions.front()));
        const GEO::vec2f uv = result->get_attributes().corner_texcoord_0.get(2);
        EXPECT_EQ(uv.x, 0.25f);
        EXPECT_EQ(uv.y, 0.75f);
        EXPECT_EQ(result->get_edge(1, 2), 1u);
        EXPECT_EQ(result->get_attributes().edge_sharpness.get(1), 0.625f);
    }
}

TEST(Graph_mesh_bake_item_test, keeps_facet_tags)
{
    const std::shared_ptr<Geometry> quad = make_quad();
    EXPECT_EQ(editor::encode_graph_mesh_bake({.geometry = quad, .ghost_geometry = nullptr})->meta.find("facet_tags"), std::string::npos);
    EXPECT_EQ(quad->add_facet_tag({.end = 1}, "top"), 1u);
    const std::optional<Graph_mesh_bake_item> encoded = editor::encode_graph_mesh_bake({.geometry = quad, .ghost_geometry = nullptr});
    ASSERT_TRUE(encoded.has_value());
    const std::optional<Graph_mesh_bake_geometry> decoded = editor::decode_graph_mesh_bake(encoded->meta, encoded->payload);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->geometry->get_facet_tag_names().get_mask("top"), 1u);
    ASSERT_EQ(decoded->geometry->get_facet_tags().size(), 1u);
    EXPECT_EQ(decoded->geometry->get_facet_tags()[0], 1u);
    nlohmann::json description = nlohmann::json::parse(encoded->meta);
    description["geometry"]["facet_tags"] = nlohmann::json::array();
    EXPECT_FALSE(editor::decode_graph_mesh_bake(description.dump(), encoded->payload).has_value());
}

TEST(Graph_mesh_bake_item_test, supports_empty_and_ghost_only_outputs)
{
    for (const std::shared_ptr<Geometry>& ghost : {std::shared_ptr<Geometry>{}, make_quad()}) {
        const std::optional<Graph_mesh_bake_item> encoded = editor::encode_graph_mesh_bake({.geometry = nullptr, .ghost_geometry = ghost});
        ASSERT_TRUE(encoded.has_value());
        const std::optional<Graph_mesh_bake_geometry> decoded = editor::decode_graph_mesh_bake(encoded->meta, encoded->payload);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_FALSE(decoded->geometry);
        EXPECT_EQ(static_cast<bool>(decoded->ghost_geometry), static_cast<bool>(ghost));
    }
}

TEST(Graph_mesh_bake_item_test, rejects_bad_version_extents_and_corrupt_payload)
{
    const std::optional<Graph_mesh_bake_item> encoded = editor::encode_graph_mesh_bake({.geometry = make_quad(), .ghost_geometry = nullptr});
    ASSERT_TRUE(encoded.has_value());
    nlohmann::json description = nlohmann::json::parse(encoded->meta);
    description["version"] = 999;
    EXPECT_FALSE(editor::decode_graph_mesh_bake(description.dump(), encoded->payload).has_value());
    description = nlohmann::json::parse(encoded->meta);
    description["geometry"]["vertices"] = 900000000;
    EXPECT_FALSE(editor::decode_graph_mesh_bake(description.dump(), encoded->payload).has_value());
    std::vector<std::byte> bytes = encoded->payload;
    bytes.front() ^= std::byte{1};
    EXPECT_FALSE(editor::decode_graph_mesh_bake(encoded->meta, bytes).has_value());

    // A valid checksum and layout still require indices inside the vertex array.
    bytes = encoded->payload;
    const std::uint32_t bad_vertex = 99;
    std::memcpy(bytes.data() + (12 * sizeof(float)) + sizeof(std::uint32_t), &bad_vertex, sizeof(bad_vertex));
    description = nlohmann::json::parse(encoded->meta);
    description["payload_hash"] = erhe::asset_store::Content_hasher::hash(bytes).to_hex();
    EXPECT_FALSE(editor::decode_graph_mesh_bake(description.dump(), bytes).has_value());
}

} // namespace
