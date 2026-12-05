#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace erhe::texgen::test {

namespace {

[[nodiscard]] auto make_node(const std::string& name, const std::string& global, std::vector<const Global_chunk*> includes) -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name     = name;
    descriptor.includes = includes;
    descriptor.global   = global;
    Output_descriptor output{};
    output.type       = Value_type::grayscale;
    output.expression = "1.0";
    descriptor.outputs.push_back(output);
    return descriptor;
}

} // anonymous namespace

TEST(Includes, chunk_precedes_node_global)
{
    const Global_chunk    chunk{"lib", "float lib_a() { return 1.0; }\n"};
    const Node_descriptor descriptor = make_node("n", "float own() { return 2.0; }\n", {&chunk});
    const Compose_node    node{descriptor, 1};
    const Composer        composer{};
    const Shader_code     shader_code = composer.compose(node, 0);
    ASSERT_EQ(shader_code.get_globals().size(), 2u);
    EXPECT_EQ(shader_code.get_globals()[0], chunk.code);
    EXPECT_EQ(shader_code.get_globals()[1], descriptor.global);
}

TEST(Includes, chunk_order_is_kept)
{
    const Global_chunk    chunk_a{"a", "float a() { return 1.0; }\n"};
    const Global_chunk    chunk_b{"b", "float b() { return 2.0; }\n"};
    const Global_chunk    chunk_c{"c", "float c() { return 3.0; }\n"};
    const Node_descriptor descriptor = make_node("n", "", {&chunk_c, &chunk_a, &chunk_b});
    const Compose_node    node{descriptor, 1};
    const Composer        composer{};
    const Shader_code     shader_code = composer.compose(node, 0);
    ASSERT_EQ(shader_code.get_globals().size(), 3u);
    EXPECT_EQ(shader_code.get_globals()[0], chunk_c.code);
    EXPECT_EQ(shader_code.get_globals()[1], chunk_a.code);
    EXPECT_EQ(shader_code.get_globals()[2], chunk_b.code);
}

TEST(Includes, shared_chunk_of_two_nodes_is_emitted_once)
{
    const Global_chunk    chunk{"lib", "float lib_a() { return 1.0; }\n"};
    const Node_descriptor descriptor_a = make_node("a", "", {&chunk});
    const Node_descriptor descriptor_b = make_node("b", "", {&chunk});
    const Compose_node    node_a{descriptor_a, 1};
    const Compose_node    node_b{descriptor_b, 2};
    const Composer        composer{};
    Shader_code           shader_code = composer.compose(node_a, 0);
    shader_code.add_globals(composer.compose(node_b, 0));
    ASSERT_EQ(shader_code.get_globals().size(), 1u);
    EXPECT_EQ(shader_code.get_globals()[0], chunk.code);
}

TEST(Includes, chunk_equal_to_node_global_is_emitted_once)
{
    const Global_chunk    chunk{"lib", "float lib_a() { return 1.0; }\n"};
    const Node_descriptor descriptor = make_node("n", chunk.code, {&chunk});
    const Compose_node    node{descriptor, 1};
    const Composer        composer{};
    const Shader_code     shader_code = composer.compose(node, 0);
    ASSERT_EQ(shader_code.get_globals().size(), 1u);
    EXPECT_EQ(shader_code.get_globals()[0], chunk.code);
}

} // namespace erhe::texgen::test
