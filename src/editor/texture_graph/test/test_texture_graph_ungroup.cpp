// Ungroup (doc/editor/texture_graph.md "Groups"): the conversion a link needs once the interface nodes it crossed are gone.

#include "texture_graph/texture_graph_ungroup.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <gtest/gtest.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace {

using erhe::texgen::Value_type;

auto conversion(const Value_type source, const std::vector<Value_type>& crossed, const Value_type sink) -> std::optional<Value_type>
{
    return editor::texture_ungroup_conversion(source, crossed, sink);
}

} // anonymous namespace

TEST(Texture_graph_ungroup, lossless_crossings_need_no_conversion)
{
    EXPECT_FALSE(conversion(Value_type::rgba,      {Value_type::rgba},      Value_type::rgba).has_value());
    EXPECT_FALSE(conversion(Value_type::grayscale, {Value_type::rgb},       Value_type::grayscale).has_value());
    EXPECT_FALSE(conversion(Value_type::rgb,       {Value_type::rgba},      Value_type::rgb).has_value());
    EXPECT_FALSE(conversion(Value_type::grayscale, {Value_type::rgb},       Value_type::rgba).has_value());
    EXPECT_FALSE(conversion(Value_type::rgba,      {Value_type::rgb},       Value_type::grayscale).has_value()); // v.r either way
    EXPECT_FALSE(conversion(Value_type::rgba,      {Value_type::grayscale}, Value_type::grayscale).has_value());
    EXPECT_FALSE(conversion(Value_type::sdf2d,     {Value_type::sdf2d},     Value_type::sdf2d).has_value());
    EXPECT_FALSE(conversion(Value_type::fill,      {Value_type::fill},      Value_type::fill).has_value());
    EXPECT_FALSE(conversion(Value_type::rgba,      {},                      Value_type::grayscale).has_value());
}

TEST(Texture_graph_ungroup, narrowing_crossings_keep_their_conversion)
{
    EXPECT_EQ(conversion(Value_type::rgba, {Value_type::grayscale}, Value_type::rgba), Value_type::grayscale);
    EXPECT_EQ(conversion(Value_type::rgb,  {Value_type::grayscale}, Value_type::rgba), Value_type::grayscale);
    EXPECT_EQ(conversion(Value_type::rgba, {Value_type::rgb},       Value_type::rgba), Value_type::rgb);       // alpha becomes 1
    // A pass-through crossing a group input and a group output: the narrowest of the two.
    EXPECT_EQ(conversion(Value_type::rgba, {Value_type::rgb, Value_type::grayscale}, Value_type::rgb), Value_type::grayscale);
    EXPECT_EQ(conversion(Value_type::rgba, {Value_type::grayscale, Value_type::rgba}, Value_type::rgba), Value_type::grayscale);
}

TEST(Texture_graph_ungroup, conversion_nodes_are_typed_identities)
{
    constexpr std::array<Value_type, 3> types{Value_type::grayscale, Value_type::rgb, Value_type::rgba};
    for (const Value_type type : types) {
        const std::string type_name{editor::texture_ungroup_conversion_type_name(type)};
        const erhe::texgen::Node_descriptor* descriptor = editor::get_texture_node_descriptor(type_name);
        ASSERT_NE(descriptor, nullptr) << type_name;
        ASSERT_FALSE(descriptor->inputs.empty());
        ASSERT_EQ(descriptor->outputs.size(), 1u);
        EXPECT_EQ(descriptor->inputs.front().type, type) << type_name;
        EXPECT_EQ(descriptor->outputs.front().type, type) << type_name;
        // The default source is the first input.
        ASSERT_FALSE(descriptor->parameters.empty());
        EXPECT_EQ(descriptor->parameters.front().default_enum_index, 0u) << type_name;
        EXPECT_EQ(descriptor->parameters.front().enum_values.front().code, "$in1($uv)") << type_name;
    }
}
