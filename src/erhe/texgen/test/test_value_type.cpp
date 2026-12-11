#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <gtest/gtest.h>

#include <string>

namespace erhe::texgen::test {

TEST(Value_type, glsl_type_names)
{
    EXPECT_STREQ(glsl_type_name(Value_type::grayscale), "float");
    EXPECT_STREQ(glsl_type_name(Value_type::rgb),       "vec3");
    EXPECT_STREQ(glsl_type_name(Value_type::rgba),      "vec4");
    EXPECT_STREQ(glsl_type_name(Value_type::sdf2d),     "float");
    EXPECT_STREQ(glsl_type_name(Value_type::fill),      "vec4");
}

TEST(Value_type, value_type_names)
{
    EXPECT_STREQ(value_type_name(Value_type::grayscale), "f");
    EXPECT_STREQ(value_type_name(Value_type::rgb),       "rgb");
    EXPECT_STREQ(value_type_name(Value_type::rgba),      "rgba");
    EXPECT_STREQ(value_type_name(Value_type::sdf2d),     "sdf2d");
    EXPECT_STREQ(value_type_name(Value_type::fill),      "fill");
}

TEST(Value_type, existing_values_are_unchanged)
{
    EXPECT_EQ(static_cast<unsigned int>(Value_type::grayscale), 0u);
    EXPECT_EQ(static_cast<unsigned int>(Value_type::rgb),       1u);
    EXPECT_EQ(static_cast<unsigned int>(Value_type::rgba),      2u);
    EXPECT_EQ(static_cast<unsigned int>(Value_type::sdf2d),     3u);
    EXPECT_EQ(static_cast<unsigned int>(Value_type::fill),      4u);
    EXPECT_EQ(value_type_count, std::size_t{5});
}

TEST(Value_type, slots_follow_material_maker)
{
    EXPECT_EQ(value_type_slot(Value_type::grayscale), 0);
    EXPECT_EQ(value_type_slot(Value_type::rgb),       0);
    EXPECT_EQ(value_type_slot(Value_type::rgba),      0);
    EXPECT_EQ(value_type_slot(Value_type::sdf2d),     1);
    EXPECT_EQ(value_type_slot(Value_type::fill),      5);
}

TEST(Value_type, link_compatibility_is_slot_equality)
{
    for (std::size_t from_index = 0; from_index < value_type_count; ++from_index) {
        for (std::size_t to_index = 0; to_index < value_type_count; ++to_index) {
            const Value_type from = static_cast<Value_type>(from_index);
            const Value_type to   = static_cast<Value_type>(to_index);
            EXPECT_EQ(is_link_compatible(from, to), (value_type_slot(from) == value_type_slot(to)))
                << value_type_name(from) << " -> " << value_type_name(to);
        }
    }
    EXPECT_TRUE (is_link_compatible(Value_type::grayscale, Value_type::rgba));
    EXPECT_TRUE (is_link_compatible(Value_type::sdf2d,     Value_type::sdf2d));
    EXPECT_TRUE (is_link_compatible(Value_type::fill,      Value_type::fill));
    EXPECT_FALSE(is_link_compatible(Value_type::sdf2d,     Value_type::grayscale));
    EXPECT_FALSE(is_link_compatible(Value_type::grayscale, Value_type::sdf2d));
    EXPECT_FALSE(is_link_compatible(Value_type::fill,      Value_type::rgba));
    EXPECT_FALSE(is_link_compatible(Value_type::sdf2d,     Value_type::fill));
}

TEST(Value_type, conversion_template_is_null_outside_slot_0)
{
    EXPECT_EQ(conversion_template(Value_type::sdf2d, Value_type::grayscale), nullptr);
    EXPECT_EQ(conversion_template(Value_type::fill,  Value_type::rgba),      nullptr);
    EXPECT_EQ(conversion_template(Value_type::rgba,  Value_type::fill),      nullptr);
    EXPECT_EQ(conversion_template(Value_type::sdf2d, Value_type::sdf2d),     nullptr);
}

TEST(Value_type, convert_identity_for_new_types)
{
    EXPECT_EQ(convert("d", Value_type::sdf2d, Value_type::sdf2d), "d");
    EXPECT_EQ(convert("f", Value_type::fill,  Value_type::fill),  "f");
}

TEST(Value_type, preview_of_slot_0_is_rgba_conversion)
{
    EXPECT_EQ(preview_function_glsl(Value_type::grayscale), nullptr);
    EXPECT_EQ(preview_function_glsl(Value_type::rgb),       nullptr);
    EXPECT_EQ(preview_function_glsl(Value_type::rgba),      nullptr);
    EXPECT_EQ(to_preview("v", Value_type::grayscale), "vec4(vec3(v), 1.0)");
    EXPECT_EQ(to_preview("v", Value_type::rgb),       "vec4(v, 1.0)");
    EXPECT_EQ(to_preview("v", Value_type::rgba),      "v");
}

TEST(Value_type, preview_of_new_types_calls_preview_function)
{
    ASSERT_NE(preview_function_glsl(Value_type::sdf2d), nullptr);
    ASSERT_NE(preview_function_glsl(Value_type::fill),  nullptr);
    EXPECT_NE(std::string{preview_function_glsl(Value_type::sdf2d)}.find("vec4 texgen_preview_sdf2d(float d)"), std::string::npos);
    EXPECT_NE(std::string{preview_function_glsl(Value_type::fill)}.find("vec4 texgen_preview_fill(vec4 f)"),    std::string::npos);
    EXPECT_EQ(to_preview("d", Value_type::sdf2d), "texgen_preview_sdf2d(d)");
    EXPECT_EQ(to_preview("f", Value_type::fill),  "texgen_preview_fill(f)");
}

namespace {

[[nodiscard]] auto make_single_output_descriptor(const Value_type type, const char* expression) -> Node_descriptor
{
    Node_descriptor descriptor{};
    descriptor.name  = "single_output";
    descriptor.label = "Single Output";
    descriptor.outputs.push_back(Output_descriptor{.type = type, .expression = expression});
    return descriptor;
}

} // anonymous namespace

TEST(Value_type, assemble_fragment_wraps_sdf2d_sink)
{
    const Node_descriptor descriptor = make_single_output_descriptor(Value_type::sdf2d, "(length(($uv) - vec2(0.5)) - 0.25)");
    const Compose_node    node{descriptor, 1};
    const Composer        composer{};
    const std::string     fragment = composer.assemble_fragment(composer.compose(node, 0));
    const std::size_t function_position = fragment.find("vec4 texgen_preview_sdf2d(float d) {");
    const std::size_t main_position     = fragment.find("void main() {");
    ASSERT_NE(function_position, std::string::npos);
    ASSERT_NE(main_position,     std::string::npos);
    EXPECT_LT(function_position, main_position);
    EXPECT_NE(fragment.find("float o1_0_0_sdf2d = "), std::string::npos);
    EXPECT_NE(fragment.find("out_color = texgen_preview_sdf2d(o1_0_0_sdf2d);"), std::string::npos);
    EXPECT_EQ(fragment.find("texgen_preview_fill"), std::string::npos);
}

TEST(Value_type, assemble_fragment_wraps_fill_sink)
{
    const Node_descriptor descriptor = make_single_output_descriptor(Value_type::fill, "vec4(($uv), 0.5, 0.5)");
    const Compose_node    node{descriptor, 1};
    const Composer        composer{};
    const std::string     fragment = composer.assemble_fragment(composer.compose(node, 0));
    EXPECT_NE(fragment.find("vec4 texgen_preview_fill(vec4 f) {"), std::string::npos);
    EXPECT_NE(fragment.find("vec4 o1_0_0_fill = "), std::string::npos);
    EXPECT_NE(fragment.find("out_color = texgen_preview_fill(o1_0_0_fill);"), std::string::npos);
    EXPECT_EQ(fragment.find("texgen_preview_sdf2d"), std::string::npos);
}

TEST(Value_type, assemble_fragment_of_slot_0_sink_has_no_preview_function)
{
    const Node_descriptor descriptor = make_single_output_descriptor(Value_type::grayscale, "0.5");
    const Compose_node    node{descriptor, 1};
    const Composer        composer{};
    const std::string     fragment = composer.assemble_fragment(composer.compose(node, 0));
    EXPECT_EQ(fragment.find("texgen_preview_"), std::string::npos);
}

TEST(Value_type, sdf2d_links_to_sdf2d_input)
{
    const Node_descriptor source_descriptor = make_single_output_descriptor(Value_type::sdf2d, "(length($uv) - 0.5)");
    Node_descriptor       sink_descriptor{};
    sink_descriptor.name  = "sdf2d_passthrough";
    sink_descriptor.label = "Sdf2d Passthrough";
    sink_descriptor.inputs.push_back(Input_descriptor{.name = "in", .type = Value_type::sdf2d, .default_expression = "1.0"});
    sink_descriptor.outputs.push_back(Output_descriptor{.type = Value_type::sdf2d, .expression = "$in($uv)"});
    const Compose_node source{source_descriptor, 1};
    Compose_node       sink  {sink_descriptor,   2};
    sink.set_input(0, &source, 0);
    const Composer    composer{};
    const std::string fragment = composer.assemble_fragment(composer.compose(sink, 0));
    // No conversion inside the slot: the source value reaches the sink as is.
    EXPECT_NE(fragment.find("float o2_0_0_sdf2d = o1_0_0_sdf2d;"), std::string::npos) << fragment;
    EXPECT_NE(fragment.find("out_color = texgen_preview_sdf2d(o2_0_0_sdf2d);"), std::string::npos);
}

TEST(Value_type, conversion_template_is_null_for_same_type)
{
    EXPECT_EQ(conversion_template(Value_type::grayscale, Value_type::grayscale), nullptr);
    EXPECT_EQ(conversion_template(Value_type::rgb,       Value_type::rgb),       nullptr);
    EXPECT_EQ(conversion_template(Value_type::rgba,      Value_type::rgba),      nullptr);
}

TEST(Value_type, convert_identity_returns_expression_unchanged)
{
    EXPECT_EQ(convert("x", Value_type::rgb, Value_type::rgb), "x");
}

TEST(Value_type, convert_grayscale_to_rgb)
{
    EXPECT_EQ(convert("v", Value_type::grayscale, Value_type::rgb), "vec3(v)");
}

TEST(Value_type, convert_grayscale_to_rgba)
{
    EXPECT_EQ(convert("v", Value_type::grayscale, Value_type::rgba), "vec4(vec3(v), 1.0)");
}

TEST(Value_type, convert_rgb_to_grayscale)
{
    EXPECT_EQ(convert("v", Value_type::rgb, Value_type::grayscale), "(dot(v, vec3(1.0))/3.0)");
}

TEST(Value_type, convert_rgb_to_rgba)
{
    EXPECT_EQ(convert("v", Value_type::rgb, Value_type::rgba), "vec4(v, 1.0)");
}

TEST(Value_type, convert_rgba_to_grayscale)
{
    EXPECT_EQ(convert("v", Value_type::rgba, Value_type::grayscale), "(dot((v).rgb, vec3(1.0))/3.0)");
}

TEST(Value_type, convert_rgba_to_rgb)
{
    EXPECT_EQ(convert("v", Value_type::rgba, Value_type::rgb), "((v).rgb)");
}

TEST(Value_type, convert_substitutes_all_placeholder_occurrences)
{
    // No MVP conversion uses $(value) twice; exercise via a compound source
    // expression to at least prove single substitution keeps the whole text.
    EXPECT_EQ(
        convert("a + b", Value_type::rgb, Value_type::rgba),
        "vec4(a + b, 1.0)"
    );
}

TEST(Value_type, convert_expression_containing_literal_placeholder_terminates)
{
    // An expression that itself contains the literal text "$(value)" must not
    // send the placeholder-replacement loop into re-matching its own
    // insertion: the search must advance past the substituted expression.
    EXPECT_EQ(
        convert("x + $(value)", Value_type::grayscale, Value_type::rgb),
        "vec3(x + $(value))"
    );
}

} // namespace erhe::texgen::test
