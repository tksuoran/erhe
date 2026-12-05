#include "test_variation_nodes_glsl.hpp"

#include "test_descriptors.hpp"

#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <string>

namespace erhe::texgen::test {

namespace {

[[nodiscard]] auto float_parameter(const char* name, const float default_value) -> Parameter_descriptor
{
    Parameter_descriptor parameter{};
    parameter.name          = name;
    parameter.kind          = Parameter_kind::float_parameter;
    parameter.default_float = default_value;
    return parameter;
}

[[nodiscard]] auto variable_parameter() -> Parameter_descriptor
{
    Parameter_descriptor parameter{};
    parameter.name = "variable";
    parameter.kind = Parameter_kind::enum_parameter;
    for (const char* component : {"x", "y", "z", "w"}) {
        parameter.enum_values.push_back(Enum_value{.label = component, .code = component});
    }
    return parameter;
}

// Layer / iterate nodes: function inputs in (and mask), v1 v2 step randomize.
[[nodiscard]] auto make_layer_descriptor(const char* name, const Value_type type, const char* instance, const bool with_mask) -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name     = name;
    descriptor.instance = instance;
    descriptor.inputs.push_back(Input_descriptor{.name = "in", .type = type, .default_expression = "1.0", .function = true});
    if (with_mask) {
        descriptor.inputs.push_back(Input_descriptor{.name = "mask", .type = Value_type::grayscale, .default_expression = "0.0", .function = true});
    }
    descriptor.parameters.push_back(variable_parameter());
    descriptor.parameters.push_back(float_parameter("v1", 0.0f));
    descriptor.parameters.push_back(float_parameter("v2", 1.0f));
    descriptor.parameters.push_back(float_parameter("step", 0.1f));
    Parameter_descriptor randomize{};
    randomize.name         = "randomize";
    randomize.kind         = Parameter_kind::bool_parameter;
    randomize.default_bool = true;
    descriptor.parameters.push_back(randomize);
    return descriptor;
}

// Diagnostic: with ERHE_TEXGEN_DUMP_DIR set the assembled fragment is written there for glslangValidator.
void dump_fragment(const Composer& composer, const Shader_code& shader_code, const char* file_name)
{
    const char* directory = std::getenv("ERHE_TEXGEN_DUMP_DIR");
    if (directory != nullptr) {
        std::ofstream{std::string{directory} + "/" + file_name} << composer.assemble_fragment(shader_code);
    }
}

} // anonymous namespace

TEST(Variation_nodes, material_maker_controlled_variation_nodes_compose)
{
    const Composer        composer{};
    const Node_descriptor noise = make_fake_noise_descriptor();
    const Compose_node    source{noise, 1};

    {
        Node_descriptor descriptor{};
        descriptor.name = "controlled_variations";
        descriptor.code = c_controlled_variations_code;
        descriptor.inputs.push_back(Input_descriptor{.name = "in", .type = Value_type::grayscale, .default_expression = "1.0", .function = true});
        descriptor.parameters.push_back(float_parameter("v0", 0.5f));
        descriptor.parameters.push_back(variable_parameter());
        descriptor.outputs.push_back(Output_descriptor{.type = Value_type::grayscale, .expression = "$in.variation($uv, _seed_variation_, $(name_uv)_cv_0)"});
        Compose_node node{descriptor, 2};
        node.set_input(0, &source, 0);
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_NE(shader_code.get_code().find("_controlled_variation_;"), std::string::npos) << shader_code.get_code();
        EXPECT_NE(shader_code.get_code().find("o2_input_in(uv, _seed_variation_, o2_0_cv_0)"), std::string::npos) << shader_code.get_code();
        dump_fragment(composer, shader_code, "controlled_variations.frag");
    }
    {
        Node_descriptor descriptor = make_layer_descriptor("iterate_variations", Value_type::grayscale, c_iterate_variations_instance, false);
        Parameter_descriptor combine{};
        combine.name = "combine";
        combine.kind = Parameter_kind::enum_parameter;
        combine.enum_values.push_back(Enum_value{.label = "max", .code = "max(v, input_v)"});
        descriptor.parameters.push_back(combine);
        descriptor.outputs.push_back(Output_descriptor{.type = Value_type::grayscale, .expression = "iterate_variations_$(name)($uv, $v1, $v2, $step)"});
        Compose_node node{descriptor, 2};
        node.set_input(0, &source, 0);
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_NE(shader_code.get_defs().find("float input_v = o2_input_in(uv, _seed_variation_, var);"), std::string::npos);
        EXPECT_NE(shader_code.get_defs().find("input_v = o2_input_in(uv, seedvar, var);"), std::string::npos);
        EXPECT_EQ(shader_code.get_defs().find("error"), std::string::npos);
        dump_fragment(composer, shader_code, "iterate_variations.frag");
    }
    {
        Node_descriptor descriptor = make_layer_descriptor("layer_variations", Value_type::grayscale, c_layer_variations_instance, true);
        descriptor.outputs.push_back(Output_descriptor{.type = Value_type::grayscale, .expression = "layer_variations_$(name)($uv, $v1, $v2, $step)"});
        Compose_node node{descriptor, 2};
        node.set_input(0, &source, 0);
        node.set_input(1, &source, 0);
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_NE(shader_code.get_defs().find("float mask_v = o2_input_mask(uv, seedvar, var);"), std::string::npos);
        EXPECT_EQ(shader_code.get_defs().find("error"), std::string::npos);
        dump_fragment(composer, shader_code, "layer_variations.frag");
    }
    {
        Node_descriptor descriptor = make_layer_descriptor("layer_variations_color", Value_type::rgba, c_layer_variations_color_instance, false);
        descriptor.outputs.push_back(Output_descriptor{.type = Value_type::rgba, .expression = "layer_variations_$(name)($uv, $v1, $v2, $step)"});
        Compose_node node{descriptor, 2};
        node.set_input(0, &source, 0);
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_EQ(shader_code.get_defs().find("error"), std::string::npos);
        dump_fragment(composer, shader_code, "layer_variations_color.frag");
    }
}

TEST(Variation_nodes, sampler_source_of_slot_zero_types_constructs)
{
    // A sampler source of type sdf2d or fill aborts in the constructor (ERHE_VERIFY); the target has
    // no death tests, so only the slot-0 types are checked.
    const Compose_node grayscale{1, 0, Value_type::grayscale};
    const Compose_node rgba     {2, 1, Value_type::rgba};
    EXPECT_TRUE(grayscale.is_sampler_source());
    EXPECT_TRUE(rgba.is_sampler_source());
}

} // namespace erhe::texgen::test
