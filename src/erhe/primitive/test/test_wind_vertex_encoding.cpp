// The wind vertex stream encoding (erhe_primitive/wind_vertex_encoding.hpp) stays inside the errors of
// doc/plans/foliage_wind.md D5.

#include "erhe_primitive/wind_vertex_encoding.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/buffer_sink.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/edge_line_vertex.hpp"
#include "erhe_primitive/primitive.hpp"

#include "erhe_buffer/ibuffer.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <random>

namespace {

using erhe::primitive::Wind_vertex_bytes;

constexpr float c_half_step = 0.5f / 255.0f;

TEST(Wind_vertex_encoding, extent_holds_roots_and_longest_branch)
{
    const std::array<glm::vec4, 3> origins{glm::vec4{0.4f, 1.5f, -0.9f, 0.0f}, glm::vec4{-0.2f, -0.3f, 0.1f, 0.0f}, glm::vec4{0.0f}};
    const std::array<glm::vec4, 1> short_axes{glm::vec4{0.5f, 0.0f, 0.0f, 0.0f}};
    EXPECT_FLOAT_EQ(erhe::primitive::compute_wind_extent(origins, short_axes), 1.8f); // 2 * |z| of the first root
    const std::array<glm::vec4, 1> long_axes{glm::vec4{0.0f, 3.0f, 4.0f, 0.0f}};
    EXPECT_FLOAT_EQ(erhe::primitive::compute_wind_extent(origins, long_axes), 5.0f);
    const std::array<glm::vec4, 1> tall{glm::vec4{0.1f, 2.5f, 0.1f, 0.0f}};
    EXPECT_FLOAT_EQ(erhe::primitive::compute_wind_extent(tall, std::span<const glm::vec4>{}), 2.5f);
    EXPECT_EQ(erhe::primitive::compute_wind_extent(std::span<const glm::vec4>{}, std::span<const glm::vec4>{}), 0.0f);
}

TEST(Wind_vertex_encoding, round_trip_stays_inside_the_stated_errors)
{
    const float extent = 3.0f;
    std::mt19937 random{1234u};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    std::uniform_real_distribution<float> signed_unit{-1.0f, 1.0f};
    for (int i = 0; i < 2000; ++i) {
        const glm::vec4 origin{0.5f * extent * signed_unit(random), extent * unit(random), 0.5f * extent * signed_unit(random), unit(random)};
        glm::vec3 direction{signed_unit(random), signed_unit(random), signed_unit(random)};
        if (glm::length(direction) < 0.1f) {
            continue;
        }
        direction = glm::normalize(direction);
        const float     length = extent * (0.02f + (0.98f * unit(random)));
        const glm::vec4 axis{length * direction, 0.999f * unit(random)};
        const glm::vec4 leaf{unit(random), signed_unit(random), unit(random), 0.0f};

        const Wind_vertex_bytes bytes = erhe::primitive::encode_wind_vertex(origin, axis, leaf, extent);
        const glm::vec4 origin_back = erhe::primitive::decode_wind_branch_origin(bytes.branch_origin, extent);
        const glm::vec4 axis_back   = erhe::primitive::decode_wind_branch_axis(bytes.branch_axis, extent);
        const glm::vec4 leaf_back   = erhe::primitive::decode_wind_leaf(bytes.leaf);
        for (int c = 0; c < 3; ++c) {
            EXPECT_LE(std::abs(origin_back[c] - origin[c]), (extent * c_half_step) + 1.0e-5f) << "origin " << c;
        }
        EXPECT_LE(std::abs(origin_back.w - origin.w), c_half_step + 1.0e-6f);
        const float length_back = glm::length(glm::vec3{axis_back});
        const float angle = std::acos(std::clamp(glm::dot(glm::vec3{axis_back} / length_back, direction), -1.0f, 1.0f));
        EXPECT_LE(angle, glm::radians(2.0f)) << "direction";
        EXPECT_LE(std::abs(length_back - length), 0.05f * length) << "length " << length;
        EXPECT_LE(std::abs(axis_back.w - axis.w), c_half_step + 1.0e-6f) << "phase";
        EXPECT_LE(std::abs(leaf_back.x - leaf.x), c_half_step + 1.0e-6f);
        EXPECT_LE(std::abs(leaf_back.z - leaf.z), c_half_step + 1.0e-6f);
        EXPECT_EQ(leaf_back.y, 0.0f) << "reserved";
        const float resonance = erhe::primitive::get_wind_branch_resonance(length);
        EXPECT_LE(std::abs(leaf_back.w - resonance), (erhe::primitive::c_wind_max_branch_resonance * c_half_step) + 1.0e-5f) << "resonance";
    }
}

// The leaf w byte: the level 1 resonance 2.55 L^-0.59 Hz of the node-space axis length, capped, 0 for no branch.
TEST(Wind_vertex_encoding, leaf_w_is_the_branch_resonance)
{
    const float max_resonance = erhe::primitive::c_wind_max_branch_resonance;
    EXPECT_EQ(erhe::primitive::get_wind_branch_resonance(0.0f), 0.0f);
    EXPECT_NEAR(erhe::primitive::get_wind_branch_resonance(1.0f), 2.55f, 1.0e-6f);
    EXPECT_NEAR(erhe::primitive::get_wind_branch_resonance(4.0f), 2.55f * std::pow(4.0f, -0.59f), 1.0e-6f);
    EXPECT_EQ(erhe::primitive::get_wind_branch_resonance(0.01f), max_resonance);
    const Wind_vertex_bytes level0 = erhe::primitive::encode_wind_vertex(glm::vec4{0.0f}, glm::vec4{0.0f}, glm::vec4{0.0f}, 2.0f);
    EXPECT_EQ(level0.leaf[3], 0u);
    EXPECT_EQ(erhe::primitive::decode_wind_leaf(level0.leaf).w, 0.0f);
    const Wind_vertex_bytes twig = erhe::primitive::encode_wind_vertex(glm::vec4{0.0f}, glm::vec4{0.0f, 0.01f, 0.0f, 0.0f}, glm::vec4{0.0f}, 2.0f);
    EXPECT_EQ(twig.leaf[3], 255u);
    EXPECT_EQ(erhe::primitive::decode_wind_leaf(twig.leaf).w, max_resonance);
}

TEST(Wind_vertex_encoding, exact_values)
{
    const float extent = 2.0f;
    // Leaf x 0 (wood, a leaf's attachment) and 1 (a leaf's tip) decode exactly; the reserved byte is 0 whatever y is.
    for (const float leaf_x : {0.0f, 1.0f}) {
        const Wind_vertex_bytes bytes = erhe::primitive::encode_wind_vertex(glm::vec4{0.0f}, glm::vec4{0.0f}, glm::vec4{leaf_x, 0.7f, 0.0f, 0.0f}, extent);
        EXPECT_EQ(erhe::primitive::decode_wind_leaf(bytes.leaf).x, leaf_x);
        EXPECT_EQ(bytes.leaf[1], 0u);
    }
    // A zero axis (level 0 only) decodes to length 0; a root at the origin and w1 = 0 decode exactly to zero w1.
    const Wind_vertex_bytes level0 = erhe::primitive::encode_wind_vertex(glm::vec4{0.0f}, glm::vec4{0.0f}, glm::vec4{0.0f}, extent);
    EXPECT_EQ(glm::length(glm::vec3{erhe::primitive::decode_wind_branch_axis(level0.branch_axis, extent)}), 0.0f);
    EXPECT_EQ(erhe::primitive::decode_wind_branch_origin(level0.branch_origin, extent).w, 0.0f);
    // A root below the node xz plane clamps to y = 0.
    const Wind_vertex_bytes below = erhe::primitive::encode_wind_vertex(glm::vec4{0.0f, -0.5f, 0.0f, 0.0f}, glm::vec4{0.0f}, glm::vec4{0.0f}, extent);
    EXPECT_EQ(erhe::primitive::decode_wind_branch_origin(below.branch_origin, extent).y, 0.0f);
}

// One triangle: vertex 0 level 0 (no attributes), vertices 1 and 2 on one branch.
void make_wind_triangle(GEO::Mesh& mesh)
{
    const GEO::index_t first = mesh.vertices.create_vertices(3);
    erhe::geometry::set_pointf(mesh.vertices, first + 0, GEO::vec3f{0.0f, 0.0f, 0.0f});
    erhe::geometry::set_pointf(mesh.vertices, first + 1, GEO::vec3f{1.0f, 1.0f, 0.0f});
    erhe::geometry::set_pointf(mesh.vertices, first + 2, GEO::vec3f{0.0f, 2.0f, 0.0f});
    mesh.facets.create_triangle(first + 0, first + 1, first + 2);
    erhe::geometry::Mesh_attributes attributes{mesh};
    for (GEO::index_t vertex : {first + 1, first + 2}) {
        const float w1 = (vertex == first + 1) ? 0.25f : 1.0f;
        attributes.vertex_wind_branch_origin.set(vertex, GEO::vec4f{0.2f, 1.0f, -0.3f, w1});
        attributes.vertex_wind_branch_axis  .set(vertex, GEO::vec4f{0.0f, 0.6f, 0.8f, 0.375f});
        attributes.vertex_wind_leaf         .set(vertex, GEO::vec4f{0.5f, -1.0f, 0.75f, 0.0f});
    }
}

TEST(Wind_vertex_encoding, mesh_extent_reads_the_attributes)
{
    GEO::Mesh plain{3, true};
    plain.vertices.create_vertices(2);
    EXPECT_FALSE(erhe::primitive::has_wind_attributes(plain));
    EXPECT_EQ(erhe::primitive::compute_wind_extent(plain), 0.0f);

    GEO::Mesh mesh{3, true};
    make_wind_triangle(mesh);
    EXPECT_TRUE(erhe::primitive::has_wind_attributes(mesh));
    // max(2 * max(|x|, |z|), y, |axis|) = max(0.6, 1.0, 1.0)
    EXPECT_FLOAT_EQ(erhe::primitive::compute_wind_extent(mesh), 1.0f);
}

TEST(Wind_vertex_encoding, primitive_builder_writes_the_encoded_stream)
{
    using erhe::dataformat::Format;
    using erhe::dataformat::Vertex_attribute_usage;
    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("wind triangle");
    make_wind_triangle(geometry->get_mesh());
    // The builder encodes against the extent of the mesh's own wind data.
    const float extent = erhe::primitive::compute_wind_extent(geometry->get_mesh());
    ASSERT_GT(extent, 0.0f);

    const erhe::dataformat::Vertex_format format{
        erhe::dataformat::Vertex_stream{0, {
            {Format::format_32_vec3_float, Vertex_attribute_usage::position, 0},
            {Format::format_8_vec4_unorm,  Vertex_attribute_usage::custom,   erhe::dataformat::custom_attribute_wind_branch_origin},
            {Format::format_8_vec4_unorm,  Vertex_attribute_usage::custom,   erhe::dataformat::custom_attribute_wind_branch_axis},
            {Format::format_8_vec4_unorm,  Vertex_attribute_usage::custom,   erhe::dataformat::custom_attribute_wind_leaf}
        }}
    };
    erhe::buffer::Cpu_buffer                vertex_buffer{"test_vertex", 64 * 1024};
    erhe::buffer::Cpu_buffer                index_buffer {"test_index",  64 * 1024};
    erhe::primitive::Cpu_vertex_buffer_sink vertex_buffer_sink{{&vertex_buffer}};
    erhe::primitive::Cpu_index_buffer_sink  index_buffer_sink {index_buffer};
    erhe::primitive::Primitive primitive{geometry};
    const erhe::primitive::Build_info build_info{
        .primitive_types = {.fill_triangles = true},
        .buffer_info = {
            .normal_style      = erhe::primitive::Normal_style::none,
            .index_type        = Format::format_32_scalar_uint,
            .vertex_format     = format,
            .vertex_buffer_sink = vertex_buffer_sink,
            .index_buffer_sink  = index_buffer_sink
        },
        .normal_style = erhe::primitive::Normal_style::none
    };
    ASSERT_TRUE(primitive.make_renderable_mesh(build_info, erhe::primitive::Normal_style::none));
    ASSERT_TRUE(primitive.render_shape);
    const erhe::primitive::Buffer_mesh& buffer_mesh = primitive.render_shape->get_renderable_mesh();
    EXPECT_EQ(buffer_mesh.wind_extent, extent);
    ASSERT_EQ(buffer_mesh.vertex_buffer_ranges.size(), 1u);
    const erhe::primitive::Buffer_range& range  = buffer_mesh.vertex_buffer_ranges.front();
    const std::size_t                    stride = format.streams.front().stride;
    ASSERT_EQ(range.count, 3u); // one vertex per corner

    const erhe::dataformat::Attribute_stream origin_attribute = format.find_attribute(Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_origin);
    const erhe::dataformat::Attribute_stream axis_attribute   = format.find_attribute(Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_axis);
    const erhe::dataformat::Attribute_stream leaf_attribute   = format.find_attribute(Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_leaf);
    ASSERT_NE(origin_attribute.attribute, nullptr);
    ASSERT_NE(axis_attribute.attribute,   nullptr);
    ASSERT_NE(leaf_attribute.attribute,   nullptr);

    const erhe::geometry::Mesh_attributes attributes{geometry->get_mesh()};
    int branch_vertex_count = 0;
    for (std::size_t vertex = 0; vertex < range.count; ++vertex) {
        const std::byte* const base = vertex_buffer.get_span().data() + range.byte_offset + (vertex * stride);
        Wind_vertex_bytes bytes{};
        std::memcpy(bytes.branch_origin.data(), base + origin_attribute.attribute->offset, 4);
        std::memcpy(bytes.branch_axis  .data(), base + axis_attribute  .attribute->offset, 4);
        std::memcpy(bytes.leaf         .data(), base + leaf_attribute  .attribute->offset, 4);
        // The fill corners are written in facet corner order.
        const GEO::index_t mesh_vertex = geometry->get_mesh().facets.vertex(0, static_cast<GEO::index_t>(vertex));
        const std::optional<GEO::vec4f> origin = attributes.vertex_wind_branch_origin.try_get(mesh_vertex);
        if (!origin.has_value()) {
            // Level 0: the axis length is 0.
            EXPECT_EQ(bytes.branch_axis[2], 0u);
            continue;
        }
        ++branch_vertex_count;
        const GEO::vec4f axis = attributes.vertex_wind_branch_axis.get(mesh_vertex);
        const GEO::vec4f leaf = attributes.vertex_wind_leaf.get(mesh_vertex);
        const Wind_vertex_bytes expected = erhe::primitive::encode_wind_vertex(
            glm::vec4{origin->x, origin->y, origin->z, origin->w},
            glm::vec4{axis.x, axis.y, axis.z, axis.w},
            glm::vec4{leaf.x, leaf.y, leaf.z, leaf.w},
            extent
        );
        EXPECT_EQ(bytes.branch_origin, expected.branch_origin);
        EXPECT_EQ(bytes.branch_axis,   expected.branch_axis);
        EXPECT_EQ(bytes.leaf,          expected.leaf);
    }
    EXPECT_EQ(branch_vertex_count, 2);
}

TEST(Wind_vertex_encoding, primitive_builder_writes_the_edge_line_wind_data)
{
    using erhe::dataformat::Format;
    using erhe::dataformat::Vertex_attribute_usage;
    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("wind triangle edges");
    GEO::Mesh& mesh = geometry->get_mesh();
    make_wind_triangle(mesh);
    for (GEO::index_t corner = 0; corner < 3; ++corner) {
        mesh.edges.create_edge(corner, (corner + 1) % 3);
    }
    const float extent = erhe::primitive::compute_wind_extent(mesh);

    const erhe::dataformat::Vertex_format format{
        erhe::dataformat::Vertex_stream{0, {
            {Format::format_32_vec3_float, Vertex_attribute_usage::position, 0},
            {Format::format_8_vec4_unorm,  Vertex_attribute_usage::custom,   erhe::dataformat::custom_attribute_wind_branch_origin},
            {Format::format_8_vec4_unorm,  Vertex_attribute_usage::custom,   erhe::dataformat::custom_attribute_wind_branch_axis},
            {Format::format_8_vec4_unorm,  Vertex_attribute_usage::custom,   erhe::dataformat::custom_attribute_wind_leaf}
        }}
    };
    // The edge-line streams as Mesh_memory lays them out, all in the one CPU buffer of binding 0.
    const erhe::dataformat::Vertex_format edge_format{
        erhe::dataformat::Vertex_stream{0, {
            {Format::format_32_vec4_float, Vertex_attribute_usage::position, 0},
            {Format::format_32_vec4_float, Vertex_attribute_usage::normal,   0}
        }}
    };
    const erhe::dataformat::Vertex_format edge_wind_format{
        erhe::dataformat::Vertex_stream{0, {
            {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_origin},
            {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_branch_axis},
            {Format::format_8_vec4_unorm, Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_wind_leaf}
        }}
    };
    ASSERT_EQ(edge_wind_format.streams.front().stride, erhe::primitive::edge_line_wind_byte_size);
    erhe::buffer::Cpu_buffer                vertex_buffer{"test_vertex", 64 * 1024};
    erhe::buffer::Cpu_buffer                index_buffer {"test_index",  64 * 1024};
    erhe::primitive::Cpu_vertex_buffer_sink vertex_buffer_sink{{&vertex_buffer}};
    erhe::primitive::Cpu_index_buffer_sink  index_buffer_sink {index_buffer};
    erhe::primitive::Primitive primitive{geometry};
    erhe::primitive::Build_info build_info{
        .primitive_types = {.fill_triangles = true, .edge_lines = true},
        .buffer_info = {
            .normal_style       = erhe::primitive::Normal_style::none,
            .index_type         = Format::format_32_scalar_uint,
            .vertex_format      = format,
            .vertex_buffer_sink = vertex_buffer_sink,
            .index_buffer_sink  = index_buffer_sink
        },
        .normal_style = erhe::primitive::Normal_style::none
    };
    build_info.buffer_info.edge_line_vertex_stream = &edge_format.streams.front();
    build_info.buffer_info.edge_line_wind_stream   = &edge_wind_format.streams.front();
    ASSERT_TRUE(primitive.make_renderable_mesh(build_info, erhe::primitive::Normal_style::none));
    ASSERT_TRUE(primitive.render_shape);
    const erhe::primitive::Buffer_mesh&  buffer_mesh = primitive.render_shape->get_renderable_mesh();
    const erhe::primitive::Buffer_range& range       = buffer_mesh.edge_line_wind_buffer_range;
    ASSERT_EQ(range.count, 2u * mesh.edges.nb());
    ASSERT_EQ(range.element_size, erhe::primitive::edge_line_wind_byte_size);

    // Each endpoint carries the bytes its fill vertex carries.
    const erhe::geometry::Mesh_attributes attributes{mesh};
    for (GEO::index_t edge = 0; edge < mesh.edges.nb(); ++edge) {
        for (GEO::index_t end = 0; end < 2; ++end) {
            const GEO::index_t mesh_vertex = mesh.edges.vertex(edge, end);
            const std::byte* const base = vertex_buffer.get_span().data() + range.byte_offset + (((2 * edge) + end) * range.element_size);
            Wind_vertex_bytes bytes{};
            std::memcpy(bytes.branch_origin.data(), base + 0, 4);
            std::memcpy(bytes.branch_axis  .data(), base + 4, 4);
            std::memcpy(bytes.leaf         .data(), base + 8, 4);
            const std::optional<GEO::vec4f> origin = attributes.vertex_wind_branch_origin.try_get(mesh_vertex);
            const std::optional<GEO::vec4f> axis   = attributes.vertex_wind_branch_axis  .try_get(mesh_vertex);
            const std::optional<GEO::vec4f> leaf   = attributes.vertex_wind_leaf         .try_get(mesh_vertex);
            const GEO::vec4f zero{0.0f, 0.0f, 0.0f, 0.0f};
            const GEO::vec4f o = origin.value_or(zero);
            const GEO::vec4f a = axis  .value_or(zero);
            const GEO::vec4f l = leaf  .value_or(zero);
            const Wind_vertex_bytes expected = erhe::primitive::encode_wind_vertex(
                glm::vec4{o.x, o.y, o.z, o.w}, glm::vec4{a.x, a.y, a.z, a.w}, glm::vec4{l.x, l.y, l.z, l.w}, extent
            );
            EXPECT_EQ(bytes.branch_origin, expected.branch_origin) << "edge " << edge << " end " << end;
            EXPECT_EQ(bytes.branch_axis,   expected.branch_axis)   << "edge " << edge << " end " << end;
            EXPECT_EQ(bytes.leaf,          expected.leaf)          << "edge " << edge << " end " << end;
        }
    }

    // Without the stream the build writes no edge-line wind data.
    erhe::primitive::Primitive plain_primitive{geometry};
    build_info.buffer_info.edge_line_wind_stream = nullptr;
    ASSERT_TRUE(plain_primitive.make_renderable_mesh(build_info, erhe::primitive::Normal_style::none));
    EXPECT_EQ(plain_primitive.render_shape->get_renderable_mesh().edge_line_wind_buffer_range.count, 0u);
}

TEST(Wind_vertex_encoding, geometry_transform_keeps_the_wind_data_consistent)
{
    GEO::Mesh mesh{3, true};
    make_wind_triangle(mesh);
    // Scale 2, then translate by (1, 0, 0).
    GEO::mat4f transform;
    transform.load_identity();
    transform(0, 0) = 2.0f;
    transform(1, 1) = 2.0f;
    transform(2, 2) = 2.0f;
    transform(0, 3) = 1.0f;
    erhe::geometry::transform_mesh(mesh, transform);
    const erhe::geometry::Mesh_attributes attributes{mesh};
    const GEO::vec4f origin = attributes.vertex_wind_branch_origin.get(1);
    const GEO::vec4f axis   = attributes.vertex_wind_branch_axis.get(1);
    const GEO::vec4f leaf   = attributes.vertex_wind_leaf.get(1);
    // The root is a point, w1 is kept.
    EXPECT_FLOAT_EQ(origin.x, 1.4f);
    EXPECT_FLOAT_EQ(origin.y, 2.0f);
    EXPECT_FLOAT_EQ(origin.z, -0.6f);
    EXPECT_FLOAT_EQ(origin.w, 0.25f);
    // The axis is a vector, the phase is kept.
    EXPECT_FLOAT_EQ(axis.x, 0.0f);
    EXPECT_FLOAT_EQ(axis.y, 1.2f);
    EXPECT_FLOAT_EQ(axis.z, 1.6f);
    EXPECT_FLOAT_EQ(axis.w, 0.375f);
    // The leaf values are not transformed.
    EXPECT_FLOAT_EQ(leaf.x, 0.5f);
    EXPECT_FLOAT_EQ(leaf.y, -1.0f);
    EXPECT_FLOAT_EQ(leaf.z, 0.75f);
    EXPECT_FALSE(attributes.vertex_wind_branch_origin.has(0));
}

} // anonymous namespace
