// The hashing of a bake's key (doc/editor/graph_texture.md "Bake keys"): what changes it and what does not.
// The walk over the nodes is checked by scripts/texture_graph_smoke_test.py section bake_key.

#include "texture_graph/bake_key.hpp"

#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/shader_code.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace editor {

namespace {

using erhe::hash::Content_hash;

auto make_descriptor(const std::string& expression) -> erhe::texgen::Node_descriptor
{
    erhe::texgen::Node_descriptor descriptor{};
    descriptor.name       = "value";
    descriptor.parameters = {erhe::texgen::Parameter_descriptor{.name = "amount", .label = "Amount", .kind = erhe::texgen::Parameter_kind::float_parameter}};
    descriptor.outputs    = {erhe::texgen::Output_descriptor{.type = erhe::texgen::Value_type::grayscale, .expression = expression}};
    return descriptor;
}

auto composition_key(const std::string& expression, const float amount, const float time = 0.0f) -> Content_hash
{
    const erhe::texgen::Node_descriptor descriptor = make_descriptor(expression);
    erhe::texgen::Compose_node          node{descriptor, 1};
    node.set_float("amount", amount);
    const erhe::texgen::Composer    composer{erhe::texgen::Compose_options{.time = time}};
    const erhe::texgen::Shader_code shader_code = composer.compose(node, 0);
    return make_composition_key(composer.assemble_fragment(shader_code), shader_code.get_uniforms(), {});
}

} // anonymous namespace

TEST(Bake_key, composition)
{
    const Content_hash key = composition_key("$uv.x * $amount", 0.5f);
    EXPECT_EQ(key, composition_key("$uv.x * $amount", 0.5f));
    EXPECT_NE(key, composition_key("$uv.x * $amount", 0.25f)) << "a parameter value";
    EXPECT_NE(key, composition_key("$uv.y * $amount", 0.5f)) << "the GLSL of a descriptor";
    EXPECT_EQ(key, composition_key("$uv.x * $amount", 0.5f, 2.0f)) << "the time of a graph that does not read it";
    EXPECT_NE(composition_key("$time * $amount", 0.5f, 1.0f), composition_key("$time * $amount", 0.5f, 2.0f)) << "$time";
}

TEST(Bake_key, samples)
{
    const Content_hash a = composition_key("$amount", 1.0f);
    const Content_hash b = composition_key("$amount", 2.0f);
    const std::vector<Bake_key_sample> ab{{.binding = 0, .key = a}, {.binding = 1, .key = b}};
    const std::vector<Bake_key_sample> ba{{.binding = 0, .key = b}, {.binding = 1, .key = a}};
    const std::vector<Bake_key_sample> only_a{{.binding = 0, .key = a}};
    EXPECT_EQ(make_composition_key("f", {}, ab), make_composition_key("f", {}, ab));
    EXPECT_NE(make_composition_key("f", {}, ab), make_composition_key("f", {}, ba));
    EXPECT_NE(make_composition_key("f", {}, ab), make_composition_key("f", {}, only_a));
    EXPECT_NE(make_composition_key("f", {}, {}), make_composition_key("f", {}, only_a));
}

TEST(Bake_key, uniform_values)
{
    const auto key = [](const erhe::texgen::Uniform& uniform) -> Content_hash {
        const std::vector<erhe::texgen::Uniform> uniforms{uniform};
        return make_composition_key("f", uniforms, {});
    };
    const erhe::texgen::Uniform array{.name = "a", .kind = erhe::texgen::Uniform_kind::vec4_array_uniform, .array_value = {{1.0f, 2.0f, 3.0f, 4.0f}}};
    erhe::texgen::Uniform       edited = array;
    edited.array_value[0][3] = 5.0f;
    EXPECT_NE(key(array), key(edited));
    erhe::texgen::Uniform       longer = array;
    longer.array_value.push_back({0.0f, 0.0f, 0.0f, 0.0f});
    EXPECT_NE(key(array), key(longer));
}

TEST(Bake_key, target)
{
    const Content_hash           composition = composition_key("$amount", 1.0f);
    const Texture_target_options options{};
    const Content_hash           key = make_target_key(composition, 512, options);
    EXPECT_EQ(key, make_target_key(composition, 512, options));
    EXPECT_NE(key, make_target_key(composition, 1024, options));
    EXPECT_NE(key, make_target_key(composition, 512, Texture_target_options{.format = Texture_target_format::srgb8}));
    EXPECT_NE(key, make_target_key(composition, 512, Texture_target_options{.filter = Texture_target_filter::nearest}));
    EXPECT_NE(key, make_target_key(composition, 512, Texture_target_options{.mipmap = Texture_target_mipmap::generated}));
}

} // namespace editor
