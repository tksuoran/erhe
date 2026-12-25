// mesh_from_triangle_soup(): the attributes of a soup reach the mesh as values, whatever component
// type they are stored in, and an attribute without a place in a mesh does not lose the mesh.

#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/triangle_soup.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_geometry/geometry.hpp"

#include <gtest/gtest.h>

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

using erhe::dataformat::Format;
using erhe::dataformat::Vertex_attribute;
using erhe::dataformat::Vertex_attribute_usage;
using erhe::dataformat::Vertex_format;
using erhe::dataformat::Vertex_stream;
using erhe::primitive::Element_mappings;
using erhe::primitive::Triangle_soup;

// One triangle; every vertex has the same bytes for each attribute after the position.
class Soup_attribute
{
public:
    Vertex_attribute          attribute;
    std::vector<std::uint8_t> bytes;
};

template <typename T>
[[nodiscard]] auto to_bytes(const std::vector<T>& values) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> bytes(values.size() * sizeof(T));
    std::memcpy(bytes.data(), values.data(), bytes.size());
    return bytes;
}

[[nodiscard]] auto make_soup(const std::vector<Soup_attribute>& soup_attributes) -> Triangle_soup
{
    std::vector<Vertex_attribute> attributes{{Format::format_16_vec3_sint, Vertex_attribute_usage::position, 0}};
    for (const Soup_attribute& soup_attribute : soup_attributes) {
        attributes.push_back(soup_attribute.attribute);
    }
    Triangle_soup soup{};
    soup.vertex_format = Vertex_format{Vertex_stream{0}};
    for (const Vertex_attribute& attribute : attributes) {
        soup.vertex_format.streams.front().emplace_back(attribute.format, attribute.usage_type, attribute.usage_index);
    }
    soup.index_data = {0, 1, 2};

    const Vertex_stream& stream = soup.vertex_format.streams.front();
    soup.vertex_data.assign(3 * stream.stride, std::uint8_t{0});
    const std::array<std::array<std::int16_t, 3>, 3> positions{{{-3, 0, 0}, {5, 0, 0}, {0, 7, -2}}};
    for (std::size_t vertex = 0; vertex < 3; ++vertex) {
        std::uint8_t* const base = soup.vertex_data.data() + (vertex * stream.stride);
        std::memcpy(base + stream.attributes[0].offset, positions[vertex].data(), sizeof(positions[vertex]));
        for (std::size_t i = 0; i < soup_attributes.size(); ++i) {
            std::memcpy(base + stream.attributes[i + 1].offset, soup_attributes[i].bytes.data(), soup_attributes[i].bytes.size());
        }
    }
    return soup;
}

} // anonymous namespace

TEST(Triangle_soup_formats, integer_attributes_become_values)
{
    const Triangle_soup soup = make_soup({
        {{Format::format_8_vec3_sint,   Vertex_attribute_usage::normal,        0}, to_bytes(std::vector<std::int8_t>  {0, 0, 1})},
        {{Format::format_8_vec4_sint,   Vertex_attribute_usage::tangent,       0}, to_bytes(std::vector<std::int8_t>  {1, 0, 0, -1})},
        {{Format::format_8_vec2_sint,   Vertex_attribute_usage::tex_coord,     0}, to_bytes(std::vector<std::int8_t>  {-2, 3})},
        {{Format::format_16_vec2_uint,  Vertex_attribute_usage::tex_coord,     1}, to_bytes(std::vector<std::uint16_t>{4, 500})},
        {{Format::format_8_vec2_snorm,  Vertex_attribute_usage::tex_coord,     2}, to_bytes(std::vector<std::int8_t>  {-127, 127})},
        {{Format::format_8_vec4_uint,   Vertex_attribute_usage::color,         0}, to_bytes(std::vector<std::uint8_t> {1, 0, 1, 1})},
        {{Format::format_16_vec4_sint,  Vertex_attribute_usage::joint_indices, 0}, to_bytes(std::vector<std::int16_t> {6, 5, 0, 0})},
        {{Format::format_8_vec4_unorm,  Vertex_attribute_usage::joint_weights, 0}, to_bytes(std::vector<std::uint8_t> {204, 51, 0, 0})}
    });
    erhe::geometry::Geometry geometry{"triangle_soup_formats"};
    Element_mappings         element_mappings;
    mesh_from_triangle_soup(soup, geometry.get_mesh(), element_mappings);
    ASSERT_EQ(geometry.get_mesh().facets.nb(), 1u);
    ASSERT_EQ(geometry.get_mesh().vertices.nb(), 3u);

    const erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    float lowest_x  = 0.0f;
    float highest_y = 0.0f;
    for (const GEO::index_t vertex : geometry.get_mesh().vertices) {
        const GEO::vec3f position = erhe::geometry::get_pointf(geometry.get_mesh().vertices, vertex);
        lowest_x  = std::min(lowest_x,  position.x);
        highest_y = std::max(highest_y, position.y);
        ASSERT_TRUE(attributes.vertex_joint_indices_0.has(vertex));
        EXPECT_EQ(attributes.vertex_joint_indices_0.get(vertex)[0], 6u);
        EXPECT_EQ(attributes.vertex_joint_indices_0.get(vertex)[1], 5u);
        ASSERT_TRUE(attributes.vertex_joint_weights_0.has(vertex));
        EXPECT_FLOAT_EQ(attributes.vertex_joint_weights_0.get(vertex)[0], 0.8f);
    }
    EXPECT_EQ(lowest_x, -3.0f);
    EXPECT_EQ(highest_y, 7.0f);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        ASSERT_TRUE(attributes.corner_normal.has(corner));
        EXPECT_EQ(attributes.corner_normal.get(corner).z, 1.0f);
        ASSERT_TRUE(attributes.corner_tangent.has(corner));
        EXPECT_EQ(attributes.corner_tangent.get(corner).x,  1.0f);
        EXPECT_EQ(attributes.corner_tangent.get(corner).w, -1.0f);
        ASSERT_TRUE(attributes.corner_texcoord_0.has(corner));
        EXPECT_EQ(attributes.corner_texcoord_0.get(corner).x, -2.0f);
        EXPECT_EQ(attributes.corner_texcoord_0.get(corner).y,  3.0f);
        ASSERT_TRUE(attributes.corner_texcoord_1.has(corner));
        EXPECT_EQ(attributes.corner_texcoord_1.get(corner).x,   4.0f);
        EXPECT_EQ(attributes.corner_texcoord_1.get(corner).y, 500.0f);
        ASSERT_TRUE(attributes.corner_texcoord_2.has(corner));
        EXPECT_EQ(attributes.corner_texcoord_2.get(corner).x, -1.0f);
        ASSERT_TRUE(attributes.corner_color_0.has(corner));
        EXPECT_EQ(attributes.corner_color_0.get(corner).x, 1.0f);
        EXPECT_EQ(attributes.corner_color_0.get(corner).y, 0.0f);
    }
}

TEST(Triangle_soup_formats, attributes_without_a_place_are_left_out)
{
    const Triangle_soup soup = make_soup({
        {{Format::format_32_vec2_float, Vertex_attribute_usage::tex_coord, 2}, to_bytes(std::vector<float>{0.25f, 0.5f})},
        {{Format::format_32_vec2_float, Vertex_attribute_usage::tex_coord, 3}, to_bytes(std::vector<float>{9.0f, 9.0f})},
        {{Format::format_32_vec4_float, Vertex_attribute_usage::color,     1}, to_bytes(std::vector<float>{0.5f, 0.5f, 0.5f, 1.0f})},
        {{Format::format_32_vec4_float, Vertex_attribute_usage::color,     2}, to_bytes(std::vector<float>{9.0f, 9.0f, 9.0f, 9.0f})},
        {{Format::format_32_vec3_float, Vertex_attribute_usage::normal,    1}, to_bytes(std::vector<float>{9.0f, 9.0f, 9.0f})},
        {{Format::format_32_vec3_float, Vertex_attribute_usage::bitangent, 0}, to_bytes(std::vector<float>{9.0f, 9.0f, 9.0f})}
    });
    erhe::geometry::Geometry geometry{"triangle_soup_extra_attributes"};
    Element_mappings         element_mappings;
    mesh_from_triangle_soup(soup, geometry.get_mesh(), element_mappings);
    ASSERT_EQ(geometry.get_mesh().facets.nb(), 1u);

    const erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        ASSERT_TRUE(attributes.corner_texcoord_2.has(corner));
        EXPECT_EQ(attributes.corner_texcoord_2.get(corner).x, 0.25f);
        ASSERT_TRUE(attributes.corner_color_1.has(corner));
        EXPECT_EQ(attributes.corner_color_1.get(corner).x, 0.5f);
        EXPECT_FALSE(attributes.corner_normal.has(corner));
    }
}
