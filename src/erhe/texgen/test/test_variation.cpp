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

[[nodiscard]] auto make_expression_descriptor(const Value_type type, const std::string& expression) -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name = "test_expression";
    Output_descriptor output{};
    output.type       = type;
    output.expression = expression;
    descriptor.outputs.push_back(output);
    return descriptor;
}

// One inline grayscale input "in" with the given default expression, a
// grayscale output with the given expression.
[[nodiscard]] auto make_variation_descriptor(
    const std::string& output_expression,
    const std::string& default_expression
) -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name = "variation";
    Input_descriptor in{};
    in.name               = "in";
    in.type               = Value_type::grayscale;
    in.default_expression = default_expression;
    descriptor.inputs.push_back(in);
    Output_descriptor output{};
    output.type       = Value_type::grayscale;
    output.expression = output_expression;
    descriptor.outputs.push_back(output);
    return descriptor;
}

constexpr const char* c_value_helper =
    "float o2_input_in(vec2 uv, float _seed_variation_) {\n"
    "float o1_0_0_f = p_o1_value;\n"
    "    return o1_0_0_f;\n"
    "}\n";

} // anonymous namespace

TEST(Variation, input_helper_takes_seed_variation)
{
    const Node_descriptor value_descriptor = make_grayscale_value_descriptor();
    const Node_descriptor blur_descriptor  = make_fake_blur_descriptor();
    const Compose_node    value{value_descriptor, 1};
    Compose_node          blur {blur_descriptor,  2};
    blur.set_input(blur.get_input_index("source"), &value, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(blur, 0);
    EXPECT_EQ(
        shader_code.get_defs(),
        "float o2_input_source(vec2 uv, float _seed_variation_) {\n"
        "float o1_0_0_f = p_o1_value;\n"
        "    return o1_0_0_f;\n"
        "}\n"
    );
}

TEST(Variation, entry_point_declares_seed_variation_before_code)
{
    const Node_descriptor descriptor = make_fake_noise_descriptor();
    const Compose_node    node{descriptor, 1};
    const Composer        composer{};
    const std::string     fragment = composer.assemble_fragment(composer.compose(node, 0));
    const std::size_t     main_position = fragment.find("void main() {\nfloat _seed_variation_ = 0.0;\nvec2 uv = v_texcoord;\n");
    ASSERT_NE(main_position, std::string::npos) << fragment;
    EXPECT_LT(main_position, fragment.find("float o1_0_0_f = test_noise(uv, (p_o1_seed + fract(_seed_variation_)));"));
}

TEST(Variation, seed_adds_fraction_of_seed_variation)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$seed");
    const Compose_node    node{descriptor, 4};
    const Composer        composer{};
    EXPECT_EQ(composer.compose(node, 0).get_code(), "float o4_0_0_f = (p_o4_seed + fract(_seed_variation_));\n");
}

TEST(Variation, rnd_seed_carries_seed_variation)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$rnd(0.0, 1.0)");
    const Compose_node    node{descriptor, 4};
    const Composer        composer{};
    EXPECT_NE(
        composer.compose(node, 0).get_code().find("param_rnd(0.0, 1.0, (p_o4_seed + fract(_seed_variation_)) + "),
        std::string::npos
    );
}

TEST(Variation, instance_functions_and_their_calls_get_seed_variation)
{
    Node_descriptor descriptor{};
    descriptor.name     = "instance_functions";
    descriptor.instance =
        "float $(name)_a(vec2 p) {\n"
        "    return p.x;\n"
        "}\n"
        "float $(name)_b() {\n"
        "    return $(name)_a(vec2($(name)_a(vec2(0.5))));\n"
        "}\n";
    descriptor.code = "float $(name_uv)_c = $(name)_b ();\n";
    Parameter_descriptor mode{};
    mode.name = "mode";
    mode.kind = Parameter_kind::enum_parameter;
    mode.enum_values.push_back(Enum_value{.label = "A", .code = "$(name)_a($uv * 2.0)"});
    descriptor.parameters.push_back(mode);
    Output_descriptor output{};
    output.type       = Value_type::grayscale;
    output.expression = "$(name_uv)_c + $(name)_a($uv) + $mode + my$(name)_a($uv)";
    descriptor.outputs.push_back(output);

    const Compose_node node{descriptor, 3};
    const Composer     composer{};
    const Shader_code  shader_code = composer.compose(node, 0);
    EXPECT_EQ(
        shader_code.get_defs(),
        "float o3_a(vec2 p, float _seed_variation_) {\n"
        "    return p.x;\n"
        "}\n"
        "float o3_b(float _seed_variation_) {\n"
        "    return o3_a(vec2(o3_a(vec2(0.5), _seed_variation_)), _seed_variation_);\n"
        "}\n"
    );
    // Calls in code, outputs and enum values; "my$(name)_a" is another identifier.
    EXPECT_EQ(
        shader_code.get_code(),
        "float o3_0_c = o3_b (_seed_variation_);\n"
        "float o3_0_1_f = o3_0_c + o3_a(uv, _seed_variation_) + o3_a(uv * 2.0, _seed_variation_) + myo3_a(uv);\n"
    );
}

TEST(Variation, variation_call_on_inline_input_uses_function_form)
{
    const Node_descriptor value_descriptor = make_grayscale_value_descriptor();
    const Node_descriptor descriptor       = make_variation_descriptor(
        "$in.variation($uv + vec2(0.5), $seed) + $in . variation($uv) + $in($uv)", "0.25"
    );
    const Compose_node value{value_descriptor, 1};
    Compose_node       node {descriptor,       2};
    node.set_input(node.get_input_index("in"), &value, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_defs(), std::string{c_value_helper});
    EXPECT_EQ(
        shader_code.get_code(),
        "float o2_0_0_f = "
        "o2_input_in(uv + vec2(0.5), (p_o2_seed + fract(_seed_variation_))) + "
        "o2_input_in(uv, _seed_variation_) + "
        "o2_input_in((uv), _seed_variation_);\n"
    );
}

TEST(Variation, variation_helper_emitted_once_across_variants)
{
    const Node_descriptor value_descriptor = make_grayscale_value_descriptor();
    const Node_descriptor descriptor       = make_variation_descriptor("$in.variation($uv, 0.5)", "0.25");
    const Node_descriptor blur_descriptor  = make_fake_blur_descriptor();
    const Compose_node value{value_descriptor, 1};
    Compose_node       node {descriptor,       2};
    Compose_node       blur {blur_descriptor,  3};
    node.set_input(node.get_input_index("in"), &value, 0);
    blur.set_input(blur.get_input_index("source"), &node, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(blur, 0);
    EXPECT_EQ(count_occurrences(shader_code.get_defs(), "float o2_input_in(vec2 uv, float _seed_variation_) {"), 1u);
}

TEST(Variation, variation_on_unconnected_input_rebinds_uv_to_coordinate)
{
    const Node_descriptor descriptor = make_variation_descriptor("$in.variation($uv * 2.0, 0.5)", "0.25 + $uv.x");
    const Compose_node    node{descriptor, 2};
    const Composer        composer{};
    const Shader_code     shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_defs(), "");
    EXPECT_EQ(shader_code.get_code(), "float o2_0_0_f = (0.25 + (uv * 2.0).x);\n");
}

TEST(Variation, nested_function_inputs_pass_seed_variation_on)
{
    // noise -> blur (function input) -> variation node (in.variation with seed 0.5)
    const Node_descriptor noise_descriptor = make_fake_noise_descriptor();
    const Node_descriptor blur_descriptor  = make_fake_blur_descriptor();
    const Node_descriptor descriptor       = make_variation_descriptor("$in.variation($uv, 0.5)", "0.0");
    const Compose_node noise{noise_descriptor, 1};
    Compose_node       blur {blur_descriptor,  2};
    Compose_node       node {descriptor,       3};
    blur.set_input(blur.get_input_index("source"), &noise, 0);
    node.set_input(node.get_input_index("in"), &blur, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(
        shader_code.get_defs(),
        "float o2_input_source(vec2 uv, float _seed_variation_) {\n"
        "float o1_0_0_f = test_noise(uv, (p_o1_seed + fract(_seed_variation_)));\n"
        "    return o1_0_0_f;\n"
        "}\n"
        "float o3_input_in(vec2 uv, float _seed_variation_) {\n"
        "float o2_0_0_f = 0.5 * (o2_input_source((uv), _seed_variation_) + o2_input_source((uv + vec2(0.01, 0.0)), _seed_variation_));\n"
        "    return o2_0_0_f;\n"
        "}\n"
    );
    EXPECT_EQ(shader_code.get_code(), "float o3_0_0_f = o3_input_in(uv, 0.5);\n");
}

TEST(Variation, buffer_sample_ignores_seed_variation)
{
    // A buffer is rendered with its own entry point; sampling it does not vary.
    const Compose_node    buffer{4, 5, Value_type::grayscale};
    const Node_descriptor descriptor = make_variation_descriptor("$in.variation($uv, 0.5)", "0.0");
    Compose_node          node{descriptor, 3};
    node.set_input(node.get_input_index("in"), &buffer, 0);

    const Composer    composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(
        shader_code.get_defs(),
        "float o3_input_in(vec2 uv, float _seed_variation_) {\n"
        "float s4_0_f = ((texture(tex_5, (uv))).r);\n"
        "    return s4_0_f;\n"
        "}\n"
    );
    EXPECT_EQ(shader_code.get_code(), "float o3_0_0_f = o3_input_in(uv, 0.5);\n");
}

TEST(Variation, unknown_input_suffix_substitutes_error_marker)
{
    const Node_descriptor descriptor = make_variation_descriptor("$in.texture($uv)", "0.0");
    const Compose_node    node{descriptor, 2};
    const Composer        composer{};
    EXPECT_NE(
        composer.compose(node, 0).get_code().find("(error: unknown suffix texture for input in)"),
        std::string::npos
    );
}

} // namespace erhe::texgen::test
