#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include "test_descriptors.hpp"

#include <gtest/gtest.h>

#include <string>

namespace erhe::texgen::test {

namespace {

[[nodiscard]] auto count_occurrences(const std::string& text, const std::string& pattern) -> std::size_t
{
    std::size_t count    = 0;
    std::size_t position = 0;
    while (true) {
        position = text.find(pattern, position);
        if (position == std::string::npos) {
            return count;
        }
        ++count;
        position += pattern.length();
    }
}

enum class Input_form : unsigned int {
    inline_input   = 0,
    function_input = 1
};

// Filter whose instance defines "<name>_sample(p)" sampling input "in" and
// multiplying by parameter "scale"; the output calls it at $uv.
[[nodiscard]] auto make_instance_descriptor(const Input_form input_form) -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name = "instance_sampler";
    Input_descriptor in{};
    in.name               = "in";
    in.type               = Value_type::grayscale;
    in.default_expression = "0.25";
    in.function           = (input_form == Input_form::function_input);
    descriptor.inputs.push_back(in);
    Parameter_descriptor scale{};
    scale.name          = "scale";
    scale.kind          = Parameter_kind::float_parameter;
    scale.default_float = 2.0f;
    descriptor.parameters.push_back(scale);
    descriptor.instance = "float $(name)_sample(vec2 p) {\n    return $in(p) * $scale;\n}\n";
    Output_descriptor output{};
    output.type       = Value_type::grayscale;
    output.expression = "$(name)_sample($uv)";
    descriptor.outputs.push_back(output);
    return descriptor;
}

// Samples its inline input "source" at two coordinates.
[[nodiscard]] auto make_two_tap_descriptor() -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name = "two_tap";
    Input_descriptor source{};
    source.name               = "source";
    source.type               = Value_type::grayscale;
    source.default_expression = "0.0";
    descriptor.inputs.push_back(source);
    Output_descriptor output{};
    output.type       = Value_type::grayscale;
    output.expression = "$source($uv) + $source($uv + vec2(0.5, 0.0))";
    descriptor.outputs.push_back(output);
    return descriptor;
}

constexpr const char* c_value_helper =
    "float o2_input_in(vec2 uv, float _seed_variation_, vec4 _controlled_variation_) {\n"
    "float o1_0_0_f = p_o1_value;\n"
    "    return o1_0_0_f;\n"
    "}\n";

} // anonymous namespace

TEST(Instance, name_and_parameters_substitute)
{
    Node_descriptor descriptor{};
    descriptor.name = "constants";
    Parameter_descriptor scale{};
    scale.name = "scale";
    scale.kind = Parameter_kind::float_parameter;
    descriptor.parameters.push_back(scale);
    descriptor.instance = "float $(name)_k() { return $scale; }\nfloat $name;";
    Output_descriptor output{};
    output.type       = Value_type::grayscale;
    output.expression = "$(name)_k()";
    descriptor.outputs.push_back(output);

    const Compose_node node{descriptor, 3};
    const Composer     composer{};
    const Shader_code  shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_defs(), "float o3_k(float _seed_variation_, vec4 _controlled_variation_) { return p_o3_scale; }\nfloat o3;\n");
    EXPECT_EQ(shader_code.get_code(), "float o3_0_0_f = o3_k(_seed_variation_, _controlled_variation_);\n");
}

TEST(Instance, non_function_input_gets_helper_emitted_and_called)
{
    const Node_descriptor value_descriptor    = make_grayscale_value_descriptor();
    const Node_descriptor instance_descriptor = make_instance_descriptor(Input_form::inline_input);
    const Compose_node    value{value_descriptor, 1};
    Compose_node          sampler{instance_descriptor, 2};
    sampler.set_input(sampler.get_input_index("in"), &value, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(sampler, 0);
    EXPECT_EQ(
        shader_code.get_defs(),
        std::string{c_value_helper} +
        "float o2_sample(vec2 p, float _seed_variation_, vec4 _controlled_variation_) {\n    return o2_input_in((p), _seed_variation_, _controlled_variation_) * p_o2_scale;\n}\n"
    );
    EXPECT_EQ(shader_code.get_code(), "float o2_0_0_f = o2_sample(uv, _seed_variation_, _controlled_variation_);\n");
}

TEST(Instance, function_input_helper_precedes_instance)
{
    const Node_descriptor value_descriptor    = make_grayscale_value_descriptor();
    const Node_descriptor instance_descriptor = make_instance_descriptor(Input_form::function_input);
    const Compose_node    value{value_descriptor, 1};
    Compose_node          sampler{instance_descriptor, 2};
    sampler.set_input(sampler.get_input_index("in"), &value, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(sampler, 0);
    EXPECT_EQ(
        shader_code.get_defs(),
        std::string{c_value_helper} +
        "float o2_sample(vec2 p, float _seed_variation_, vec4 _controlled_variation_) {\n    return o2_input_in((p), _seed_variation_, _controlled_variation_) * p_o2_scale;\n}\n"
    );
}

TEST(Instance, unconnected_input_uses_default_expression)
{
    const Node_descriptor instance_descriptor = make_instance_descriptor(Input_form::inline_input);
    const Compose_node    sampler{instance_descriptor, 2};
    const Composer        composer{};
    const Shader_code     shader_code = composer.compose(sampler, 0);
    EXPECT_EQ(shader_code.get_defs(), "float o2_sample(vec2 p, float _seed_variation_, vec4 _controlled_variation_) {\n    return (0.25) * p_o2_scale;\n}\n");
}

TEST(Instance, input_sampled_in_code_and_instance)
{
    for (const Input_form input_form : {Input_form::inline_input, Input_form::function_input}) {
        Node_descriptor descriptor = make_instance_descriptor(input_form);
        descriptor.code = "float $(name_uv)_direct = $in($uv);\n";
        descriptor.outputs[0].expression = "$(name_uv)_direct + $(name)_sample($uv)";
        const Node_descriptor value_descriptor = make_grayscale_value_descriptor();
        const Compose_node    value{value_descriptor, 1};
        Compose_node          sampler{descriptor, 2};
        sampler.set_input(sampler.get_input_index("in"), &value, 0);

        const Composer    composer{};
        const Shader_code shader_code = composer.compose(sampler, 0);
        // One helper, used by the instance in either form.
        EXPECT_EQ(
            shader_code.get_defs(),
            std::string{c_value_helper} +
            "float o2_sample(vec2 p, float _seed_variation_, vec4 _controlled_variation_) {\n    return o2_input_in((p), _seed_variation_, _controlled_variation_) * p_o2_scale;\n}\n"
        );
        if (input_form == Input_form::inline_input) {
            // code keeps sampling the inline input inline
            EXPECT_EQ(
                shader_code.get_code(),
                "float o1_0_0_f = p_o1_value;\n"
                "float o2_0_direct = o1_0_0_f;\n"
                "float o2_0_1_f = o2_0_direct + o2_sample(uv, _seed_variation_, _controlled_variation_);\n"
            );
        } else {
            EXPECT_EQ(
                shader_code.get_code(),
                "float o2_0_direct = o2_input_in((uv), _seed_variation_, _controlled_variation_);\n"
                "float o2_0_1_f = o2_0_direct + o2_sample(uv, _seed_variation_, _controlled_variation_);\n"
            );
        }
        ASSERT_EQ(shader_code.get_uniforms().size(), 2u);
    }
}

TEST(Instance, two_instances_of_one_descriptor)
{
    const Node_descriptor descriptor = make_instance_descriptor(Input_form::inline_input);
    const Compose_node    first{descriptor, 2};
    Compose_node          second{descriptor, 3};
    second.set_input(second.get_input_index("in"), &first, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(second, 0);
    EXPECT_EQ(
        shader_code.get_defs(),
        "float o2_sample(vec2 p, float _seed_variation_, vec4 _controlled_variation_) {\n    return (0.25) * p_o2_scale;\n}\n"
        "float o3_input_in(vec2 uv, float _seed_variation_, vec4 _controlled_variation_) {\n"
        "float o2_0_0_f = o2_sample(uv, _seed_variation_, _controlled_variation_);\n"
        "    return o2_0_0_f;\n"
        "}\n"
        "float o3_sample(vec2 p, float _seed_variation_, vec4 _controlled_variation_) {\n    return o3_input_in((p), _seed_variation_, _controlled_variation_) * p_o3_scale;\n}\n"
    );
    EXPECT_EQ(shader_code.get_code(), "float o3_0_0_f = o3_sample(uv, _seed_variation_, _controlled_variation_);\n");
}

TEST(Instance, emitted_once_per_composition)
{
    const Node_descriptor value_descriptor    = make_grayscale_value_descriptor();
    const Node_descriptor instance_descriptor = make_instance_descriptor(Input_form::inline_input);
    const Node_descriptor two_tap_descriptor  = make_two_tap_descriptor();
    const Compose_node    value{value_descriptor, 1};
    Compose_node          sampler{instance_descriptor, 2};
    Compose_node          two_tap{two_tap_descriptor, 4};
    sampler.set_input(sampler.get_input_index("in"), &value, 0);
    two_tap.set_input(two_tap.get_input_index("source"), &sampler, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(two_tap, 0);
    const std::string& defs = shader_code.get_defs();
    EXPECT_EQ(count_occurrences(defs, "float o2_sample(vec2 p, float _seed_variation_, vec4 _controlled_variation_)"), 1u);
    EXPECT_EQ(count_occurrences(defs, "float o2_input_in(vec2 uv, float _seed_variation_, vec4 _controlled_variation_)"), 1u);
    EXPECT_LT(defs.find("float o2_input_in(vec2 uv, float _seed_variation_, vec4 _controlled_variation_)"), defs.find("float o2_sample(vec2 p, float _seed_variation_, vec4 _controlled_variation_)"));
    EXPECT_EQ(count_occurrences(shader_code.get_code(), "o2_sample("), 2u);
}

TEST(Instance, seed_only_in_instance_is_used)
{
    Node_descriptor descriptor{};
    descriptor.name     = "seeded";
    descriptor.instance = "float $(name)_seed() { return $seed; }\n";
    Output_descriptor output{};
    output.type       = Value_type::grayscale;
    output.expression = "$(name)_seed()";
    descriptor.outputs.push_back(output);
    EXPECT_TRUE(descriptor.uses_seed());

    const Compose_node node{descriptor, 5};
    const Composer     composer{};
    const Shader_code  shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_defs(), "float o5_seed(float _seed_variation_, vec4 _controlled_variation_) { return (p_o5_seed + fract(_seed_variation_)); }\n");
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    EXPECT_EQ(shader_code.get_uniforms()[0].name, "p_o5_seed");
}

} // namespace erhe::texgen::test
