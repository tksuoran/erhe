#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <gtest/gtest.h>

#include <list>
#include <string>
#include <vector>

namespace erhe::texgen::test {

namespace {

// Descriptor with a single output expression and no inputs/parameters
// unless added by the caller.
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

} // anonymous namespace

// Values that name parameters again: each composition ends, with an error marker instead of a text without end.
TEST(Substitution, values_that_name_parameters_without_end_are_an_error)
{
    const auto compose = [](const std::vector<std::string>& values) -> std::string {
        Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$p0");
        for (std::size_t i = 0; i < values.size(); ++i) {
            Parameter_descriptor parameter{};
            parameter.name = "p" + std::to_string(i);
            parameter.kind = Parameter_kind::enum_parameter;
            parameter.enum_values.push_back(Enum_value{.label = "only", .code = values[i]});
            descriptor.parameters.push_back(parameter);
        }
        const Compose_node node{descriptor, 1};
        return Composer{}.compose(node, 0).get_code();
    };
    EXPECT_EQ(compose({"$p1", "$p2 + $p2", "0.5"}), "float o1_0_0_f = 0.5 + 0.5;\n");
    for (const std::vector<std::string>& values : {
        std::vector<std::string>{"$p0"},
        std::vector<std::string>{"$p0$p0"},
        std::vector<std::string>{"$p1", "$p0"},
        std::vector<std::string>{"$p1$p1$p1$p1$p1$p1$p1$p1", "$p2$p2$p2$p2$p2$p2$p2$p2", "$p3$p3$p3$p3$p3$p3$p3$p3", "$p4$p4$p4$p4$p4$p4$p4$p4", "$p5$p5$p5$p5$p5$p5$p5$p5", "$p6$p6$p6$p6$p6$p6$p6$p6", "$p7$p7$p7$p7$p7$p7$p7$p7", "$p8$p8$p8$p8$p8$p8$p8$p8", "1"}
    }) {
        EXPECT_NE(compose(values).find("(error: too many replacements)"), std::string::npos) << values.front();
    }
}

TEST(Substitution, a_default_expression_that_samples_its_own_input_is_an_error)
{
    for (const std::string expression : {"$i($uv)", "$i($uv) + $i($uv)"}) {
        Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$i($uv)");
        Input_descriptor input{};
        input.name               = "i";
        input.type               = Value_type::grayscale;
        input.default_expression = expression;
        descriptor.inputs.push_back(input);
        const Compose_node node{descriptor, 1};
        EXPECT_NE(Composer{}.compose(node, 0).get_code().find("(error: cycle)"), std::string::npos) << expression;
    }
}

// The recursion of the composition fits the stack of the main thread down to its depth limit.
TEST(Substitution, a_chain_deeper_than_the_limit_is_an_error)
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$i($uv)");
    Input_descriptor input{};
    input.name               = "i";
    input.type               = Value_type::grayscale;
    input.default_expression = "0.5";
    descriptor.inputs.push_back(input);
    std::list<Compose_node> nodes; // a list: the nodes name each other by address
    nodes.emplace_back(descriptor, 1);
    for (int id = 2; id <= 300; ++id) {
        const Compose_node& source = nodes.back();
        nodes.emplace_back(descriptor, id).set_input(0, &source, 0);
    }
    EXPECT_NE(Composer{}.compose(nodes.back(), 0).get_code().find("(error: max depth)"), std::string::npos);
}

TEST(Substitution, float_parameter_becomes_uniform_reference)
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$value");
    Parameter_descriptor parameter{};
    parameter.name          = "value";
    parameter.kind          = Parameter_kind::float_parameter;
    parameter.default_float = 0.5f;
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 1};
    node.set_float("value", 0.75f);
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);

    EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = p_o1_value;\n");
    EXPECT_EQ(shader_code.get_output_expression(), "o1_0_0_f");
    EXPECT_EQ(shader_code.get_output_type(), Value_type::grayscale);
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    const Uniform& uniform = shader_code.get_uniforms()[0];
    EXPECT_EQ(uniform.name, "p_o1_value");
    EXPECT_EQ(uniform.kind, Uniform_kind::float_uniform);
    EXPECT_FLOAT_EQ(uniform.value[0], 0.75f);
}

TEST(Substitution, color_parameter_becomes_vec4_uniform_reference)
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::rgba, "$tint");
    Parameter_descriptor parameter{};
    parameter.name = "tint";
    parameter.kind = Parameter_kind::color_parameter;
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 3};
    node.set_color("tint", {0.1f, 0.2f, 0.3f, 0.4f});
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);

    EXPECT_EQ(shader_code.get_code(), "vec4 o3_0_0_rgba = p_o3_tint;\n");
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    const Uniform& uniform = shader_code.get_uniforms()[0];
    EXPECT_EQ(uniform.name, "p_o3_tint");
    EXPECT_EQ(uniform.kind, Uniform_kind::vec4_uniform);
    EXPECT_FLOAT_EQ(uniform.value[0], 0.1f);
    EXPECT_FLOAT_EQ(uniform.value[1], 0.2f);
    EXPECT_FLOAT_EQ(uniform.value[2], 0.3f);
    EXPECT_FLOAT_EQ(uniform.value[3], 0.4f);
}

TEST(Substitution, bool_parameter_substitutes_literal)
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$tiled ? 1.0 : 0.0");
    Parameter_descriptor parameter{};
    parameter.name         = "tiled";
    parameter.kind         = Parameter_kind::bool_parameter;
    parameter.default_bool = false;
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 1};
    const Composer composer{};
    {
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = false ? 1.0 : 0.0;\n");
    }
    node.set_bool("tiled", true);
    {
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = true ? 1.0 : 0.0;\n");
    }
    // Bool parameters do not create uniforms
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_TRUE(shader_code.get_uniforms().empty());
}

TEST(Substitution, size_parameter_substitutes_power_of_two_float_literal)
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$resolution");
    Parameter_descriptor parameter{};
    parameter.name                  = "resolution";
    parameter.kind                  = Parameter_kind::size_parameter;
    parameter.default_size_exponent = 4;
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 1};
    const Composer composer{};
    {
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = 16.0;\n");
    }
    node.set_size_exponent("resolution", 10);
    {
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = 1024.0;\n");
    }
}

TEST(Substitution, enum_parameter_substitutes_code_fragment)
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "(1.0 $operation 2.0)");
    Parameter_descriptor parameter{};
    parameter.name = "operation";
    parameter.kind = Parameter_kind::enum_parameter;
    parameter.enum_values.push_back(Enum_value{.label = "Add",      .code = "+"});
    parameter.enum_values.push_back(Enum_value{.label = "Multiply", .code = "*"});
    parameter.default_enum_index = 0;
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 1};
    const Composer composer{};
    {
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = (1.0 + 2.0);\n");
    }
    node.set_enum_index("operation", 1);
    {
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = (1.0 * 2.0);\n");
    }
    // An out-of-range index (from MCP set_parameter or a hand-edited graph
    // file) must clamp to the last valid value, not abort: it degrades to the
    // highest enum choice and still composes a valid fragment.
    node.set_enum_index("operation", 99);
    {
        const Shader_code shader_code = composer.compose(node, 0);
        EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = (1.0 * 2.0);\n");
    }
}

TEST(Substitution, enum_parameter_word_form_glues_as_function_name_prefix)
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "blend_$mode(1.0, 2.0)");
    Parameter_descriptor parameter{};
    parameter.name = "mode";
    parameter.kind = Parameter_kind::enum_parameter;
    parameter.enum_values.push_back(Enum_value{.label = "Multiply", .code = "multiply"});
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = blend_multiply(1.0, 2.0);\n");
}

TEST(Substitution, parenthesized_form_glues_against_adjacent_identifier_text)
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "(uv).$(axis)");
    Parameter_descriptor parameter{};
    parameter.name = "axis";
    parameter.kind = Parameter_kind::enum_parameter;
    parameter.enum_values.push_back(Enum_value{.label = "X", .code = "x"});
    parameter.enum_values.push_back(Enum_value{.label = "Y", .code = "y"});
    parameter.default_enum_index = 1;
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = (uv).y;\n");
}

TEST(Substitution, longest_identifier_match_wins_over_shorter_builtin)
{
    // "$uv_scale" must resolve the parameter "uv_scale", never "$uv"
    // followed by the literal text "_scale".
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "($uv).x * $uv_scale");
    Parameter_descriptor parameter{};
    parameter.name          = "uv_scale";
    parameter.kind          = Parameter_kind::float_parameter;
    parameter.default_float = 2.0f;
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = (uv).x * p_o1_uv_scale;\n");
}

TEST(Substitution, uv_builtin_resolves_to_current_coordinate_expression)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "($uv).x");
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = (uv).x;\n");
}

TEST(Substitution, name_builtin_resolves_to_node_id)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$name");
    const Compose_node node{descriptor, 42};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o42_0_0_f = o42;\n");
}

TEST(Substitution, time_builtin_resolves_to_elapsed_time)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$time");
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = elapsed_time;\n");
    EXPECT_TRUE(shader_code.reads_time());
}

TEST(Substitution, time_uniform_carries_the_options_time)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$time");
    const Compose_node node{descriptor, 1};
    Compose_options options{};
    options.uniform_accessor_prefix = "params.";
    options.time                    = 1.5f;
    const Composer composer{options};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = params.elapsed_time;\n");
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    EXPECT_EQ(shader_code.get_uniforms()[0].name, "elapsed_time");
    EXPECT_EQ(shader_code.get_uniforms()[0].value[0], 1.5f);
}

TEST(Substitution, no_time_uniform_without_time)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "0.5");
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    EXPECT_FALSE(composer.compose(node, 0).reads_time());
}

TEST(Substitution, seed_builtin_creates_per_node_seed_uniform)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$seed");
    Compose_node node{descriptor, 7};
    node.set_seed(0.25f);
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o7_0_0_f = (p_o7_seed + fract(_seed_variation_));\n");
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    EXPECT_EQ(shader_code.get_uniforms()[0].name, "p_o7_seed");
    EXPECT_EQ(shader_code.get_uniforms()[0].kind, Uniform_kind::float_uniform);
    EXPECT_FLOAT_EQ(shader_code.get_uniforms()[0].value[0], 0.25f);
}

TEST(Substitution, unknown_variable_substitutes_error_marker)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$nosuch");
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_NE(shader_code.get_code().find("(error: nosuch not found)"), std::string::npos);
}

namespace {

[[nodiscard]] auto compose_code(const std::string& code, const std::string& expression) -> std::string
{
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, expression);
    descriptor.code = code;
    Input_descriptor in{};
    in.name               = "in";
    in.type               = Value_type::rgba;
    in.default_expression = "vec4(1.0)";
    descriptor.inputs.push_back(in);
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    return composer.compose(node, 0).get_code();
}

} // anonymous namespace

TEST(Substitution, unknown_variable_in_line_comment_is_written_as_its_name)
{
    const std::string code = compose_code("// vec2 m = vec2($strength*$u);\n", "0.5");
    EXPECT_EQ(code.find("(error:"), std::string::npos) << code;
    EXPECT_NE(code.find("// vec2 m = vec2(strength*u);"), std::string::npos) << code;
}

TEST(Substitution, unknown_variable_in_block_comment_is_written_as_its_name)
{
    const std::string code = compose_code("/* uses\n $strength */\n", "0.5");
    EXPECT_EQ(code.find("(error:"), std::string::npos) << code;
    EXPECT_NE(code.find("/* uses\n strength */"), std::string::npos) << code;
}

TEST(Substitution, unresolved_input_forms_in_comment_are_written_as_their_names)
{
    const std::string code = compose_code("// $in.texture, $in\n", "0.5");
    EXPECT_EQ(code.find("(error:"), std::string::npos) << code;
    EXPECT_NE(code.find("// in.texture, in"), std::string::npos) << code;
}

TEST(Substitution, known_variable_in_comment_is_substituted)
{
    // As Material Maker: substitution does not skip comments.
    const std::string code = compose_code("// node $name\n", "0.5");
    EXPECT_NE(code.find("// node o1"), std::string::npos) << code;
}

TEST(Substitution, unknown_variable_after_a_comment_still_substitutes_error_marker)
{
    EXPECT_NE(compose_code("// note\nfloat $(name_uv)_x = $nosuch;\n", "0.5").find("(error: nosuch not found)"), std::string::npos);
    EXPECT_NE(compose_code("/* note */ float $(name_uv)_x = $nosuch;\n", "0.5").find("(error: nosuch not found)"), std::string::npos);
    EXPECT_NE(compose_code("", "$in").find("(error: input in used without coordinates)"), std::string::npos);
}

TEST(Substitution, rnd_rewrites_to_param_rnd_with_seed_offset)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$rnd(0.0, 1.0)");
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_NE(shader_code.get_code().find("param_rnd(0.0, 1.0, (p_o1_seed + fract(_seed_variation_)) + "), std::string::npos);
    // $rnd usage implies seed usage -> seed uniform registered
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    EXPECT_EQ(shader_code.get_uniforms()[0].name, "p_o1_seed");
}

TEST(Substitution, rnd_positional_offsets_differ_per_occurrence)
{
    const Node_descriptor descriptor = make_expression_descriptor(
        Value_type::grayscale,
        "$rnd(0.0, 1.0) + $rnd(0.0, 1.0)"
    );
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    const std::string& code = shader_code.get_code();

    const std::string pattern{"param_rnd(0.0, 1.0, (p_o1_seed + fract(_seed_variation_)) + "};
    const std::size_t first = code.find(pattern);
    ASSERT_NE(first, std::string::npos);
    const std::size_t second = code.find(pattern, first + pattern.length());
    ASSERT_NE(second, std::string::npos);

    const std::size_t first_offset_begin  = first + pattern.length();
    const std::size_t second_offset_begin = second + pattern.length();
    const std::string first_offset  = code.substr(first_offset_begin,  code.find(')', first_offset_begin)  - first_offset_begin);
    const std::string second_offset = code.substr(second_offset_begin, code.find(')', second_offset_begin) - second_offset_begin);
    EXPECT_NE(first_offset, second_offset);
}

TEST(Substitution, rndi_rewrites_to_param_rndi_with_seed_offset)
{
    const Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$rndi(0.0, 4.0)");
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_NE(shader_code.get_code().find("param_rndi(0.0, 4.0, (p_o1_seed + fract(_seed_variation_)) + "), std::string::npos);
    // $rndi usage implies seed usage -> seed uniform registered
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    EXPECT_EQ(shader_code.get_uniforms()[0].name, "p_o1_seed");
}

TEST(Substitution, nested_rnd_inside_argument_is_also_rewritten)
{
    const Node_descriptor descriptor = make_expression_descriptor(
        Value_type::grayscale,
        "$rnd($rnd(0.0, 1.0), 2.0)"
    );
    const Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    const std::string& code = shader_code.get_code();

    // Both the outer and the nested $rnd are rewritten; none remain.
    std::size_t param_rnd_count = 0;
    std::size_t position        = 0;
    while (true) {
        position = code.find("param_rnd(", position);
        if (position == std::string::npos) {
            break;
        }
        ++param_rnd_count;
        position += 1;
    }
    EXPECT_EQ(param_rnd_count, 2u);
    EXPECT_EQ(code.find("$rnd("), std::string::npos);
}

TEST(Substitution, code_and_two_outputs_get_three_distinct_rnd_offsets)
{
    // A source with an inline code stanza and two outputs, each starting with
    // $rnd at the same character position. The per-template offset base (17
    // apart, like Material Maker) must decorrelate all three.
    Node_descriptor source_descriptor{};
    source_descriptor.name = "rnd_triple";
    source_descriptor.code = "float $(name_uv)_k = $rnd(0.0, 1.0);\n";
    Output_descriptor o0{};
    o0.type       = Value_type::grayscale;
    o0.expression = "$rnd(0.0, 1.0)";
    source_descriptor.outputs.push_back(o0);
    Output_descriptor o1{};
    o1.type       = Value_type::grayscale;
    o1.expression = "$rnd(0.0, 1.0)";
    source_descriptor.outputs.push_back(o1);

    // Consumer summing both source outputs to force all three stanzas.
    Node_descriptor consumer_descriptor{};
    consumer_descriptor.name = "sum_two";
    Input_descriptor a{};
    a.name               = "a";
    a.type               = Value_type::grayscale;
    a.default_expression = "0.0";
    consumer_descriptor.inputs.push_back(a);
    Input_descriptor b{};
    b.name               = "b";
    b.type               = Value_type::grayscale;
    b.default_expression = "0.0";
    consumer_descriptor.inputs.push_back(b);
    Output_descriptor out{};
    out.type       = Value_type::grayscale;
    out.expression = "$a($uv) + $b($uv)";
    consumer_descriptor.outputs.push_back(out);

    const Compose_node source  {source_descriptor,   1};
    Compose_node       consumer{consumer_descriptor, 2};
    consumer.set_input(consumer.get_input_index("a"), &source, 0);
    consumer.set_input(consumer.get_input_index("b"), &source, 1);

    const Composer composer{};
    const Shader_code shader_code = composer.compose(consumer, 0);
    const std::string& code = shader_code.get_code();

    // Collect all three "$seed + <offset>" values.
    const std::string pattern{"param_rnd(0.0, 1.0, (p_o1_seed + fract(_seed_variation_)) + "};
    std::vector<std::string> offsets;
    std::size_t position = 0;
    while (true) {
        position = code.find(pattern, position);
        if (position == std::string::npos) {
            break;
        }
        const std::size_t begin = position + pattern.length();
        const std::size_t end   = code.find(')', begin);
        offsets.push_back(code.substr(begin, end - begin));
        position = begin;
    }
    ASSERT_EQ(offsets.size(), 3u);
    EXPECT_NE(offsets[0], offsets[1]);
    EXPECT_NE(offsets[0], offsets[2]);
    EXPECT_NE(offsets[1], offsets[2]);
}

TEST(Substitution, trailing_glue_parenthesized_form_for_user_parameter)
{
    // "$(color)suffix" must glue the parameter substitution against the
    // trailing identifier text - the parenthesized form's parsing must not
    // consume "suffix".
    Node_descriptor descriptor = make_expression_descriptor(Value_type::grayscale, "$(prefix)_tail");
    Parameter_descriptor parameter{};
    parameter.name = "prefix";
    parameter.kind = Parameter_kind::enum_parameter;
    parameter.enum_values.push_back(Enum_value{.label = "Foo", .code = "foo"});
    descriptor.parameters.push_back(parameter);

    Compose_node node{descriptor, 1};
    const Composer composer{};
    const Shader_code shader_code = composer.compose(node, 0);
    EXPECT_EQ(shader_code.get_code(), "float o1_0_0_f = foo_tail;\n");
}

TEST(Substitution, uniform_accessor_prefix_applies_to_seed_and_rnd_expansion)
{
    // In UBO mode with an accessor prefix, both the plain $seed reference and
    // the $seed injected by $rnd expansion must be prefixed.
    const Node_descriptor descriptor = make_expression_descriptor(
        Value_type::grayscale,
        "$seed + $rnd(0.0, 1.0)"
    );
    Compose_node node{descriptor, 7};
    node.set_seed(0.25f);

    Compose_options options{};
    options.uniform_accessor_prefix  = "params.";
    options.uniform_declaration_mode = Uniform_declaration_mode::none;
    const Composer composer{options};
    const Shader_code shader_code = composer.compose(node, 0);
    const std::string& code = shader_code.get_code();

    EXPECT_NE(code.find("(params.p_o7_seed + fract(_seed_variation_)) + param_rnd(0.0, 1.0, (params.p_o7_seed + fract(_seed_variation_)) + "), std::string::npos);
    // The registered uniform name stays unprefixed (it is the UBO member name).
    ASSERT_EQ(shader_code.get_uniforms().size(), 1u);
    EXPECT_EQ(shader_code.get_uniforms()[0].name, "p_o7_seed");
}

} // namespace erhe::texgen::test
