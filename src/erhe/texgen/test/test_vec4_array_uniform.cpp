#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <vector>

namespace erhe::texgen::test {

namespace {

// A built-in node's shape: the global reads the array by name, the output calls the global.
auto make_array_reader_descriptor() -> Node_descriptor
{
    Node_descriptor d;
    d.name    = "array_reader";
    d.global  = "float array_reader(vec2 uv) { return params.slots_a[1].y * uv.x; }\n";
    d.outputs = {Output_descriptor{.type = Value_type::grayscale, .expression = "array_reader($uv)"}};
    return d;
}

} // anonymous namespace

TEST(Vec4_array_uniform, registered_with_the_node)
{
    const Node_descriptor descriptor = make_array_reader_descriptor();
    Compose_node          node{descriptor, 4};
    const std::vector<std::array<float, 4>> values{{1.0f, 2.0f, 3.0f, 4.0f}, {5.0f, 6.0f, 7.0f, 8.0f}, {0.0f, 0.0f, 0.0f, 0.0f}};
    node.set_vec4_array_uniform("slots_a", values);

    const Composer    composer{Compose_options{.uniform_accessor_prefix = "params.", .uniform_declaration_mode = Uniform_declaration_mode::none}};
    const Shader_code shader_code = composer.compose(node, 0);
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    const Uniform& uniform = shader_code.get_uniforms()[0];
    EXPECT_EQ(uniform.name, "slots_a"); // as given: the global names it
    EXPECT_EQ(uniform.kind, Uniform_kind::vec4_array_uniform);
    EXPECT_EQ(uniform.array_value, values);

    const std::string fragment = composer.assemble_fragment(shader_code);
    EXPECT_NE(fragment.find("params.slots_a[1].y"), std::string::npos) << fragment;
    EXPECT_EQ(fragment.find("uniform vec4"), std::string::npos) << fragment; // the caller declares the block
}

TEST(Vec4_array_uniform, value_edit_keeps_the_fragment)
{
    const Node_descriptor descriptor = make_array_reader_descriptor();
    Compose_node          node{descriptor, 4};
    node.set_vec4_array_uniform("slots_a", std::vector<std::array<float, 4>>{{1.0f, 2.0f, 3.0f, 4.0f}, {5.0f, 6.0f, 7.0f, 8.0f}});
    const Composer    composer{Compose_options{.uniform_accessor_prefix = "params.", .uniform_declaration_mode = Uniform_declaration_mode::none}};
    const Shader_code before = composer.compose(node, 0);

    node.set_vec4_array_uniform("slots_a", std::vector<std::array<float, 4>>{{1.0f, 2.0f, 3.0f, 4.0f}, {5.0f, -6.0f, 7.0f, 8.0f}});
    const Shader_code after = composer.compose(node, 0);

    EXPECT_EQ(composer.assemble_fragment(before), composer.assemble_fragment(after));
    ASSERT_EQ(before.get_uniforms().size(), 1u);
    ASSERT_EQ(after.get_uniforms().size(), 1u);
    EXPECT_EQ(before.get_uniforms()[0].name, after.get_uniforms()[0].name);
    EXPECT_EQ(before.get_uniforms()[0].kind, after.get_uniforms()[0].kind);
    EXPECT_EQ(before.get_uniforms()[0].array_value.size(), after.get_uniforms()[0].array_value.size());
    EXPECT_FLOAT_EQ(after.get_uniforms()[0].array_value[1][1], -6.0f);
}

TEST(Vec4_array_uniform, plain_declaration)
{
    Node_descriptor descriptor = make_array_reader_descriptor();
    descriptor.global = "float array_reader(vec2 uv) { return slots_a[0].x * uv.x; }\n";
    Compose_node node{descriptor, 1};
    node.set_vec4_array_uniform("slots_a", std::vector<std::array<float, 4>>{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.5f, 0.0f, 0.0f}});
    const Composer    composer{};
    const std::string fragment = composer.assemble_fragment(composer.compose(node, 0));
    EXPECT_NE(
        fragment.find(
            "uniform vec4 slots_a[2] = vec4[2](vec4(1.000000000, 0.000000000, 0.000000000, 0.000000000), "
            "vec4(0.000000000, 0.500000000, 0.000000000, 0.000000000));\n"
        ),
        std::string::npos
    ) << fragment;
}

TEST(Vec4_array_uniform, shared_name_registers_once)
{
    // Two nodes that render the same function name one array: one uniform.
    const Node_descriptor descriptor = make_array_reader_descriptor();
    Node_descriptor       sum_descriptor;
    sum_descriptor.name    = "sum";
    sum_descriptor.inputs  = {
        Input_descriptor{.name = "a", .type = Value_type::grayscale, .default_expression = "0.0"},
        Input_descriptor{.name = "b", .type = Value_type::grayscale, .default_expression = "0.0"}
    };
    sum_descriptor.outputs = {Output_descriptor{.type = Value_type::grayscale, .expression = "$a($uv) + $b($uv)"}};

    const std::vector<std::array<float, 4>> values{{1.0f, 2.0f, 3.0f, 4.0f}, {5.0f, 6.0f, 7.0f, 8.0f}};
    Compose_node a{descriptor, 1};
    Compose_node b{descriptor, 2};
    a.set_vec4_array_uniform("slots_a", values);
    b.set_vec4_array_uniform("slots_a", values);
    Compose_node sum{sum_descriptor, 3};
    sum.set_input(0, &a, 0);
    sum.set_input(1, &b, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(sum, 0);
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    EXPECT_EQ(shader_code.get_uniforms()[0].kind, Uniform_kind::vec4_array_uniform);
}

TEST(Vec4_array_uniform, second_set_replaces_values)
{
    const Node_descriptor descriptor = make_array_reader_descriptor();
    Compose_node          node{descriptor, 1};
    node.set_vec4_array_uniform("slots_a", std::vector<std::array<float, 4>>{{1.0f, 0.0f, 0.0f, 0.0f}});
    node.set_vec4_array_uniform("slots_a", std::vector<std::array<float, 4>>{{2.0f, 0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f, 0.0f}});
    ASSERT_EQ(node.get_vec4_array_uniforms().size(), 1u);
    EXPECT_EQ(node.get_vec4_array_uniforms()[0].values.size(), 2u);
}

} // namespace erhe::texgen::test
