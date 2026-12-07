// Embedded node descriptors (doc/plans/material_maker_import.md D9): the
// model-to-descriptor function, its limits, and the graph JSON "descriptors" form.

#include "texture_graph/embedded_descriptor.hpp"

#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

namespace editor {
namespace {

using erhe::texgen::Parameter_kind;
using erhe::texgen::Value_type;
using json = nlohmann::json;

// An inline shader node as a .ptex holds it: generic ports, an include, every parameter kind.
auto shader_node() -> json
{
    return json::parse(R"json({
        "name": "node_7",
        "type": "shader",
        "node_position": {"x": 10, "y": 20},
        "parameters": {"amount": 0.25, "mode": 1, "tint": {"r": 1, "g": 0.5, "b": 0, "a": 1, "type": "Color"}, "steps": 9},
        "shader_model": {
            "name": "My Inline Node",
            "includes": ["blend", ""],
            "global": ["float my_inline_helper(float x) {", "    return x * 2.0;", "}"],
            "instance": "",
            "code": "#forfloat $(name_uv)_v = $in#($uv).r;#end",
            "inputs": [
                {"name": "in#", "label": "Input #", "type": "rgba", "default": "0.5"},
                {"name": "mask", "type": "f", "default": "1.0", "function": true},
                {"name": "color", "type": "rgb", "default": "vec4(0.2)"}
            ],
            "outputs": [
                {"f": "my_inline_helper($(name_uv)_v) * $amount", "type": "f"},
                {"rgba": "vec4($tint.rgb, 1.0)"}
            ],
            "parameters": [
                {"name": "amount", "label": "2:Amount", "type": "float", "default": 0.5, "min": 0, "max": 2, "step": 0.1},
                {"name": "mode", "label": "", "shortdesc": "Mode", "type": "enum", "default": 0,
                 "values": [{"name": "A", "value": "a"}, {"name": "B", "value": "b"}]},
                {"name": "tint", "type": "color", "default": {"r": 0, "g": 0, "b": 0, "a": 1}},
                {"name": "flag", "type": "boolean", "default": true},
                {"name": "steps", "type": "size", "first": 4, "last": 10, "default": 6},
                {"name": "ramp", "type": "gradient", "default": {"interpolation": 2,
                 "points": [{"pos": 0, "r": 0, "g": 0, "b": 0, "a": 1}, {"pos": 1, "r": 1, "g": 1, "b": 1, "a": 1}]}},
                {"name": "shape", "type": "curve", "default": {"points": [{"x": 0, "y": 0, "ls": 0, "rs": 1}, {"x": 1, "y": 1, "ls": 1, "rs": 0}]}},
                {"name": "outline", "type": "polygon", "default": {"points": [{"x": 0.1, "y": 0.1}, {"x": 0.9, "y": 0.1}, {"x": 0.5, "y": 0.9}]}}
            ]
        }
    })json");
}

auto refusal_of(const json& node) -> std::string
{
    const Embedded_descriptor_result result = make_embedded_descriptor("inline_node", node);
    EXPECT_FALSE(result.embedded);
    return result.refusal;
}

TEST(Embedded_descriptor, valid_model)
{
    const Embedded_descriptor_result result = make_embedded_descriptor("inline_node", shader_node());
    ASSERT_TRUE(result.embedded) << result.refusal;
    const erhe::texgen::Node_descriptor& d = result.embedded->descriptor;
    EXPECT_EQ(d.name, "inline_node");
    EXPECT_EQ(d.label, "My Inline Node");
    ASSERT_EQ(d.includes.size(), 1u);
    EXPECT_EQ(d.includes[0]->name, "blend");
    // A function the global defines takes the descriptor's name as a suffix.
    EXPECT_EQ(d.global, "float inline_node_my_inline_helper(float x) {\n    return x * 2.0;\n}");
    EXPECT_EQ(d.outputs[0].expression, "inline_node_my_inline_helper($(name_uv)_v) * $amount");
    // Generic ports at arity 1.
    EXPECT_EQ(d.code, "float $(name_uv)_v = $in1($uv).r;");
    ASSERT_EQ(d.inputs.size(), 3u);
    EXPECT_EQ(d.inputs[0].name, "in1");
    EXPECT_EQ(d.inputs[0].type, Value_type::rgba);
    EXPECT_EQ(d.inputs[0].default_expression, "vec4(0.5)");
    EXPECT_EQ(d.inputs[1].type, Value_type::grayscale);
    EXPECT_TRUE(d.inputs[1].function);
    EXPECT_EQ(d.inputs[2].default_expression, "vec3(0.2)");
    ASSERT_EQ(d.outputs.size(), 2u);
    EXPECT_EQ(d.outputs[0].type, Value_type::grayscale);
    EXPECT_EQ(d.outputs[1].type, Value_type::rgba);
    EXPECT_EQ(d.outputs[1].expression, "vec4($tint.rgb, 1.0)");

    ASSERT_EQ(d.parameters.size(), 8u);
    EXPECT_EQ(d.parameters[0].kind, Parameter_kind::float_parameter);
    EXPECT_EQ(d.parameters[0].label, "Amount");
    EXPECT_FLOAT_EQ(d.parameters[0].default_float, 0.25f); // the instance block's value
    EXPECT_FLOAT_EQ(d.parameters[0].max_value, 2.0f);
    EXPECT_EQ(d.parameters[1].kind, Parameter_kind::enum_parameter);
    EXPECT_EQ(d.parameters[1].label, "Mode");
    EXPECT_EQ(d.parameters[1].default_enum_index, 1u);
    EXPECT_EQ(d.parameters[1].enum_values[1].code, "b");
    EXPECT_EQ(d.parameters[2].kind, Parameter_kind::color_parameter);
    EXPECT_FLOAT_EQ(d.parameters[2].default_color[1], 0.5f);
    EXPECT_EQ(d.parameters[3].kind, Parameter_kind::bool_parameter);
    EXPECT_TRUE(d.parameters[3].default_bool);
    EXPECT_EQ(d.parameters[4].kind, Parameter_kind::size_parameter);
    EXPECT_EQ(d.parameters[4].default_size_exponent, 9);
    EXPECT_EQ(d.parameters[4].max_size_exponent, 10);
    EXPECT_EQ(d.parameters[5].kind, Parameter_kind::gradient_parameter);
    EXPECT_EQ(d.parameters[5].default_gradient_stops.size(), 2u);
    EXPECT_EQ(d.parameters[5].default_gradient_interpolation, erhe::texgen::Gradient_interpolation::smoothstep);
    EXPECT_EQ(d.parameters[6].kind, Parameter_kind::curve_parameter);
    EXPECT_FLOAT_EQ(d.parameters[6].default_curve_points[0].right_slope, 1.0f);
    EXPECT_EQ(d.parameters[7].kind, Parameter_kind::polygon_parameter);
    EXPECT_TRUE(d.parameters[7].polygon_closed);
    EXPECT_EQ(d.parameters[7].default_polygon_points.size(), 3u);

    // The saved source is the shader_model and the instance values, nothing of the node's placement.
    EXPECT_TRUE(result.embedded->source.contains("shader_model"));
    EXPECT_TRUE(result.embedded->source.contains("parameters"));
    EXPECT_FALSE(result.embedded->source.contains("node_position"));
}

TEST(Embedded_descriptor, limits_refused_with_reason)
{
    {
        json node = shader_node();
        node["shader_model"]["includes"] = json::array({"no_such_include"});
        EXPECT_NE(refusal_of(node).find("include 'no_such_include'"), std::string::npos);
    }
    {
        json node = shader_node();
        node["shader_model"]["inputs"][1]["type"] = "sdf3d";
        EXPECT_NE(refusal_of(node).find("input 'mask' has type 'sdf3d'"), std::string::npos);
    }
    {
        json node = shader_node();
        node["shader_model"]["outputs"] = json::array({json{{"sdf3d", "length($uv)"}}});
        EXPECT_NE(refusal_of(node).find("output has type 'sdf3d'"), std::string::npos);
    }
    for (const char* field : {"custom", "exports", "preview_shader", "template"}) {
        json node = shader_node();
        node["shader_model"][field] = "something";
        EXPECT_NE(refusal_of(node).find(std::string{"shader_model field '"} + field + "'"), std::string::npos) << field;
    }
    {
        // An empty unsupported field is no use of it (mmg_convert.py tests truthiness).
        json node = shader_node();
        node["shader_model"]["custom"] = "";
        EXPECT_TRUE(make_embedded_descriptor("inline_node", node).embedded);
    }
    {
        json node = shader_node();
        node["shader_model"]["global"] = std::string(embedded_descriptor_max_glsl_bytes + 1, ' ');
        EXPECT_NE(refusal_of(node).find("bytes of GLSL, over the limit"), std::string::npos);
    }
    {
        json node = shader_node();
        node["shader_model"]["parameters"][0]["type"] = "file";
        EXPECT_NE(refusal_of(node).find("parameter 'amount' has type 'file'"), std::string::npos);
    }
    {
        json node = shader_node();
        node["shader_model"]["parameters"][1]["values"] = json::array();
        EXPECT_NE(refusal_of(node).find("enum parameter 'mode' has no values"), std::string::npos);
    }
    {
        json node = shader_node();
        node["shader_model"]["outputs"] = json::array();
        EXPECT_NE(refusal_of(node).find("no output"), std::string::npos);
    }
    EXPECT_NE(refusal_of(json{{"name", "x"}}).find("no shader_model"), std::string::npos);
    EXPECT_NE(refusal_of(json::array()).find("no shader_model"), std::string::npos);
    {
        json node = shader_node();
        node["shader_model"]["inputs"] = "not an array";
        EXPECT_NE(refusal_of(node).find("'inputs' is not an array"), std::string::npos);
    }
    EXPECT_NE(make_embedded_descriptor("", shader_node()).refusal.find("name is empty"), std::string::npos);
    EXPECT_NE(make_embedded_descriptor("bad name", shader_node()).refusal.find("has a character"), std::string::npos);
    EXPECT_NE(make_embedded_descriptor(std::string(embedded_descriptor_max_name_bytes + 1, 'a'), shader_node()).refusal.find("over"), std::string::npos);
}

TEST(Embedded_descriptor, item_names_refused_with_reason)
{
    {
        // Two parameters of different kinds under one name would reach Compose_node::set_color("a") on a float.
        json node = shader_node();
        node["shader_model"]["parameters"][0]["name"] = "tint";
        EXPECT_NE(refusal_of(node).find("the parameter name 'tint' is taken"), std::string::npos) << refusal_of(node);
    }
    {
        json node = shader_node();
        node["shader_model"]["inputs"][2]["name"] = "mask";
        EXPECT_NE(refusal_of(node).find("the input name 'mask' is taken"), std::string::npos) << refusal_of(node);
    }
    {
        // The node's parameters JSON holds its expressions under this key ("Parameter expressions").
        json node = shader_node();
        node["shader_model"]["parameters"][3]["name"] = "expressions";
        EXPECT_NE(refusal_of(node).find("the parameter name 'expressions' is reserved"), std::string::npos) << refusal_of(node);
    }
    for (const char* bad : {"a b", "a;}", "1st", "", "x-y", "p.q"}) {
        json node = shader_node();
        node["shader_model"]["parameters"][0]["name"] = bad;
        EXPECT_NE(refusal_of(node).find("parameter name '" + std::string{bad} + "' is not an identifier"), std::string::npos) << bad;
    }
    for (const char* bad : {"in put", "m)ask", "9"}) {
        json node = shader_node();
        node["shader_model"]["inputs"][1]["name"] = bad;
        EXPECT_NE(refusal_of(node).find("input name '" + std::string{bad} + "' is not an identifier"), std::string::npos) << bad;
    }
    {
        // $amount would resolve to the input, so an input and a parameter do not share a name either.
        json node = shader_node();
        node["shader_model"]["inputs"][1]["name"] = "amount";
        EXPECT_NE(refusal_of(node).find("the parameter name 'amount' is taken"), std::string::npos) << refusal_of(node);
    }
    {
        // The graph JSON form refuses the entry, so the graph load fails instead of aborting.
        json entry = shader_node();
        entry["shader_model"]["parameters"][2]["name"] = "amount";
        entry["name"] = "dup";
        Embedded_descriptor_table table;
        EXPECT_NE(table.read_json(json::array({entry})).find("the parameter name 'amount' is taken"), std::string::npos);
        EXPECT_TRUE(table.get_entries().empty());
    }
}

TEST(Embedded_descriptor, glsl_reserved_words_renamed)
{
    // Material Maker's Levels: 'input' is an identifier in Godot and reserved in GLSL.
    json node = shader_node();
    node["shader_model"]["global"] = "vec4 adjust(vec4 input, float sample1) {\n\tinput = input * 2.0e1;\n\treturn input;\n}";
    node["shader_model"]["code"]   = "vec4 $(name_uv)_output = adjust($input($uv), 1.0);";
    node["shader_model"]["inputs"][2]["name"] = "input";
    node["shader_model"]["outputs"][1]["rgba"] = "$(name_uv)_output + vec4($tint.rgb, $(input)(0.0).r) /* this */";
    node["shader_model"]["parameters"][1]["values"][0]["value"] = "filter(x)";
    const Embedded_descriptor_result result = make_embedded_descriptor("inline_node", node);
    ASSERT_TRUE(result.embedded) << result.refusal;
    const erhe::texgen::Node_descriptor& d = result.embedded->descriptor;
    EXPECT_EQ(d.global, "vec4 inline_node_adjust(vec4 mm_input, float sample1) {\n\tmm_input = mm_input * 2.0e1;\n\treturn mm_input;\n}");
    EXPECT_EQ(d.code, "vec4 $(name_uv)_output = inline_node_adjust($input($uv), 1.0);");
    EXPECT_EQ(d.inputs[2].name, "input");
    EXPECT_EQ(d.outputs[1].expression, "$(name_uv)_output + vec4($tint.rgb, $(input)(0.0).r) /* this */"); // a comment keeps its words
    EXPECT_EQ(d.parameters[1].enum_values[0].code, "mm_filter(x)");
    // The saved source keeps Material Maker's text.
    EXPECT_EQ(result.embedded->source["shader_model"]["global"].get<std::string>().find("mm_"), std::string::npos);

    node["shader_model"]["instance"] = "float mm_input;";
    EXPECT_NE(refusal_of(node).find("reserved word 'input' is an identifier and its rename 'mm_input' is taken"), std::string::npos) << refusal_of(node);
}

TEST(Embedded_descriptor, global_functions_renamed)
{
    // An old inline copy of tones defines adjust_levels with another text than erhe's tones.
    json node = shader_node();
    node["shader_model"]["global"] =
        "vec4 adjust_levels(vec4 c);\n"
        "vec4 adjust_levels(vec4 c) { return clamp(c, 0.0, 1.0); }\n"
        "float max(float a, float b, float c) { return max(a, max(b, c)); }\n"
        "float blend_normal(float a) { return a; }";
    node["shader_model"]["code"] = "vec4 $(name_uv)_l = adjust_levels($in1($uv)); float $(name_uv)_s = $in1.adjust_levels;";
    const Embedded_descriptor_result result = make_embedded_descriptor("mm_inline_0123:x", node);
    ASSERT_TRUE(result.embedded) << result.refusal;
    const erhe::texgen::Node_descriptor& d = result.embedded->descriptor;
    // Built-ins and the functions of an include ("blend") keep their names; members are no calls.
    EXPECT_EQ(d.global,
        "vec4 mm_inline_0123_x_adjust_levels(vec4 c);\n"
        "vec4 mm_inline_0123_x_adjust_levels(vec4 c) { return clamp(c, 0.0, 1.0); }\n"
        "float max(float a, float b, float c) { return max(a, max(b, c)); }\n"
        "float blend_normal(float a) { return a; }");
    EXPECT_EQ(d.code, "vec4 $(name_uv)_l = mm_inline_0123_x_adjust_levels($in1($uv)); float $(name_uv)_s = $in1.adjust_levels;");

    node["shader_model"]["instance"] = "float mm_inline_0123_x_adjust_levels;";
    const Embedded_descriptor_result taken = make_embedded_descriptor("mm_inline_0123:x", node);
    EXPECT_FALSE(taken.embedded);
    EXPECT_NE(taken.refusal.find("cannot be renamed 'mm_inline_0123_x_adjust_levels'"), std::string::npos) << taken.refusal;
}

TEST(Embedded_descriptor, global_function_scan_ignores_comments)
{
    json node = shader_node();
    node["shader_model"]["global"] =
        "// float foo(float a) {\n"
        "/* float foo2(float a); */\n"
        "float bar(float a) {\n"
        "    // find the root\n"
        "    if (a > 0.0) {\n"
        "        return a;\n"
        "    }\n"
        "    /* a comment\n"
        "       ending in a word */ if (a < 0.0) {\n"
        "        return -a;\n"
        "    }\n"
        "    return 0.0;\n"
        "}";
    node["shader_model"]["code"] = "float $(name_uv)_f = bar(1.0) + foo + foo2;";
    const Embedded_descriptor_result result = make_embedded_descriptor("mm_inline_0123:x", node);
    ASSERT_TRUE(result.embedded) << result.refusal;
    const erhe::texgen::Node_descriptor& d = result.embedded->descriptor;
    // Only bar is a function; no word before an if is one, and a comment's foo is no definition.
    EXPECT_NE(d.global.find("float mm_inline_0123_x_bar(float a) {"), std::string::npos) << d.global;
    EXPECT_EQ(d.global.find("mm_inline_0123_x_if"), std::string::npos) << d.global;
    EXPECT_EQ(d.global.find("mm_inline_0123_x_foo"), std::string::npos) << d.global;
    EXPECT_EQ(d.global.find("mm_inline_0123_x_foo2"), std::string::npos) << d.global;
    EXPECT_EQ(d.code, "float $(name_uv)_f = mm_inline_0123_x_bar(1.0) + foo + foo2;");
}

// A model that builds a function's name from a placeholder (Mirror+: uvmirror_$direction).
TEST(Embedded_descriptor, composed_function_names_are_renamed_with_their_functions)
{
    json node = shader_node();
    node["shader_model"]["global"] =
        "vec2 uvmirror_h(vec2 uv, float offset) { return vec2(abs(uv.x - offset), uv.y); }\n"
        "vec2 uvmirror_v(vec2 uv, float offset) { return vec2(uv.x, abs(uv.y - offset)); }";
    node["shader_model"]["code"] = "vec2 $(name_uv)_m = uvmirror_$mode($uv, $amount);";
    node["shader_model"]["parameters"][1]["values"] = json::parse(R"json([{"name": "Horizontal", "value": "h"}, {"name": "Vertical", "value": "v"}])json");
    const Embedded_descriptor_result result = make_embedded_descriptor("mm_inline_0123", node);
    ASSERT_TRUE(result.embedded) << result.refusal;
    const erhe::texgen::Node_descriptor& d = result.embedded->descriptor;
    EXPECT_NE(d.global.find("vec2 mm_inline_0123_uvmirror_h("), std::string::npos) << d.global;
    EXPECT_NE(d.global.find("vec2 mm_inline_0123_uvmirror_v("), std::string::npos) << d.global;
    EXPECT_EQ(d.code, "vec2 $(name_uv)_m = mm_inline_0123_uvmirror_$mode($uv, $amount);");
}

// blend_$mode where the include defines blend_normal and the global blend_exclusion (Blend with a formula, G9).
TEST(Embedded_descriptor, composed_function_names_rename_only_the_global_expansions)
{
    json node = shader_node();
    node["shader_model"]["global"] = "vec3 blend_exclusion(vec2 uv, vec3 c1, vec3 c2, float opacity) { return c1 + c2 - 2.0 * c1 * c2; }";
    node["shader_model"]["code"] = "vec3 $(name_uv)_b = blend_$mode($uv, vec3(0.5), vec3(0.25), $amount);";
    node["shader_model"]["parameters"][1]["values"] = json::parse(R"json([{"name": "Normal", "value": "normal"}, {"name": "Exclusion", "value": "exclusion"}])json");
    const Embedded_descriptor_result mixed = make_embedded_descriptor("mm_expr_0123", node);
    ASSERT_TRUE(mixed.embedded) << mixed.refusal;
    const erhe::texgen::Node_descriptor& d = mixed.embedded->descriptor;
    EXPECT_NE(d.global.find("vec3 mm_expr_0123_blend_exclusion("), std::string::npos) << d.global;
    EXPECT_EQ(d.code, "vec3 $(name_uv)_b = $mode($uv, vec3(0.5), vec3(0.25), $amount);");
    const std::vector<erhe::texgen::Parameter_descriptor>::const_iterator mode = std::find_if(d.parameters.begin(), d.parameters.end(), [](const erhe::texgen::Parameter_descriptor& p) { return p.name == "mode"; });
    ASSERT_NE(mode, d.parameters.end());
    ASSERT_EQ(mode->enum_values.size(), 2u);
    EXPECT_EQ(mode->enum_values[0].code, "blend_normal");
    EXPECT_EQ(mode->enum_values[1].code, "mm_expr_0123_blend_exclusion");

    // Every expansion an include function: the call name stays.
    node["shader_model"]["parameters"][1]["values"] = json::parse(R"json([{"name": "Normal", "value": "normal"}, {"name": "Multiply", "value": "multiply"}])json");
    const Embedded_descriptor_result included = make_embedded_descriptor("mm_expr_0123", node);
    ASSERT_TRUE(included.embedded) << included.refusal;
    EXPECT_EQ(included.embedded->descriptor.code, "vec3 $(name_uv)_b = blend_$mode($uv, vec3(0.5), vec3(0.25), $amount);");

    // A mixed placeholder with another use cannot change its values.
    node["shader_model"]["parameters"][1]["values"] = json::parse(R"json([{"name": "Normal", "value": "normal"}, {"name": "Exclusion", "value": "exclusion"}])json");
    node["shader_model"]["code"] = "vec3 $(name_uv)_b = blend_$mode($uv, vec3(0.5), vec3(0.25), $amount); float $(name_uv)_m = $mode;";
    const Embedded_descriptor_result refused = make_embedded_descriptor("mm_expr_0123", node);
    EXPECT_FALSE(refused.embedded);
    EXPECT_NE(refused.refusal.find("blend_$mode"), std::string::npos) << refused.refusal;
}

// A model of Material Maker's int $seed (2020-03 .. 2021-09: voronoi of 00055_stone_brick_wall) gets int($seed).
TEST(Embedded_descriptor, int_seed_models_take_the_seed_as_int)
{
    json node = shader_node();
    node["shader_model"]["global"] = "vec4 cells(vec2 uv, float randomness, int seed) { return vec4(uv, randomness, float(seed)); }";
    node["shader_model"]["code"] = "vec4 $(name_uv)_c = cells($uv, $amount, $seed);";
    node["shader_model"]["outputs"][0]["f"] = "$(name_uv)_c.w + float($(seed))";
    const Embedded_descriptor_result old_seed = make_embedded_descriptor("mm_inline_0123", node);
    ASSERT_TRUE(old_seed.embedded) << old_seed.refusal;
    EXPECT_EQ(old_seed.embedded->descriptor.code, "vec4 $(name_uv)_c = mm_inline_0123_cells($uv, $amount, int($seed));");
    EXPECT_EQ(old_seed.embedded->descriptor.outputs[0].expression, "$(name_uv)_c.w + float(int($(seed)))");

    // A call name built from a placeholder (voronoi_$(algo) of 00059_bark).
    node["shader_model"]["global"] = "vec4 cells_a(vec2 uv, float randomness, int seed) { return vec4(uv, randomness, float(seed)); }";
    node["shader_model"]["code"] = "vec4 $(name_uv)_c = cells_$(mode)($uv, $amount, $seed);";
    node["shader_model"]["parameters"][1]["values"] = json::parse(R"json([{"name": "A", "value": "a"}])json");
    const Embedded_descriptor_result composed = make_embedded_descriptor("mm_inline_0123", node);
    ASSERT_TRUE(composed.embedded) << composed.refusal;
    EXPECT_EQ(composed.embedded->descriptor.code, "vec4 $(name_uv)_c = mm_inline_0123_cells_$(mode)($uv, $amount, int($seed));");

    // A float seed parameter is today's model: $seed stays as it is.
    node["shader_model"]["code"] = "vec4 $(name_uv)_c = cells($uv, $amount, $seed);";
    node["shader_model"]["global"] = "vec4 cells(vec2 uv, float randomness, float seed) { return vec4(uv, randomness, seed); }";
    const Embedded_descriptor_result new_seed = make_embedded_descriptor("mm_inline_0123", node);
    ASSERT_TRUE(new_seed.embedded) << new_seed.refusal;
    EXPECT_EQ(new_seed.embedded->descriptor.code, "vec4 $(name_uv)_c = mm_inline_0123_cells($uv, $amount, $seed);");
    EXPECT_EQ(new_seed.embedded->descriptor.outputs[0].expression, "$(name_uv)_c.w + float($(seed))");
}

// Godot's PI, TAU and E: an include chunk for each one a model uses and does not declare.
TEST(Embedded_descriptor, godot_constants_come_from_include_chunks)
{
    json node = shader_node();
    node["shader_model"]["code"] = "float $(name_uv)_a = $amount * PI * TAU; // E is only a comment word";
    node["shader_model"]["global"] = "const float TAU = 6.0;\n";
    const Embedded_descriptor_result result = make_embedded_descriptor("constants", node);
    ASSERT_TRUE(result.embedded) << result.refusal;
    const erhe::texgen::Node_descriptor& d = result.embedded->descriptor;
    ASSERT_EQ(d.includes.size(), 2u); // the model's own include, then PI; TAU is declared and E is unused
    EXPECT_NE(d.includes[1]->code.find("const float PI ="), std::string::npos);
    for (const erhe::texgen::Global_chunk* chunk : d.includes) {
        EXPECT_EQ(chunk->code.find("TAU"), std::string::npos);
        EXPECT_EQ(chunk->code.find("const float E "), std::string::npos);
    }

    // Two nodes of one model compose with the constant declared once.
    const erhe::texgen::Composer composer{};
    const erhe::texgen::Compose_node compose_node{d, 1};
    const std::string fragment = composer.assemble_fragment(composer.compose(compose_node, 0));
    EXPECT_EQ(fragment.find("(error:"), std::string::npos);
    const std::size_t first = fragment.find("const float PI =");
    ASSERT_NE(first, std::string::npos);
    EXPECT_EQ(fragment.find("const float PI =", first + 1), std::string::npos);
}

TEST(Embedded_descriptor, shadowed_builtins_renamed)
{
    // Material Maker's Skewed Uneven Bricks: a parameter 'round' and calls of round() in one function.
    json node = shader_node();
    node["shader_model"]["global"] =
        "float bricks_shape(vec2 uv, float mortar, float round, float floor) {\n"
        "\tfloat f = round(uv.x);\n"
        "\tvec2 d = vec2(round+mortar) + vec2(floor);\n"
        "\treturn f - round * s.round;\n"
        "}";
    node["shader_model"]["code"] = "float $(name_uv)_b = bricks_shape($uv, 0.1, $round, 0.0);";
    const Embedded_descriptor_result result = make_embedded_descriptor("inline_node", node);
    ASSERT_TRUE(result.embedded) << result.refusal;
    const erhe::texgen::Node_descriptor& d = result.embedded->descriptor;
    // floor is declared but never called: it keeps its name.
    EXPECT_EQ(d.global,
        "float inline_node_bricks_shape(vec2 uv, float mortar, float mm_round, float floor) {\n"
        "\tfloat f = round(uv.x);\n"
        "\tvec2 d = vec2(mm_round+mortar) + vec2(floor);\n"
        "\treturn f - mm_round * s.round;\n"
        "}");
    EXPECT_EQ(d.code, "float $(name_uv)_b = inline_node_bricks_shape($uv, 0.1, $round, 0.0);");

    node["shader_model"]["instance"] = "float mm_round;";
    EXPECT_NE(refusal_of(node).find("the variable 'round' hides the GLSL built-in function and its rename 'mm_round' is taken"), std::string::npos) << refusal_of(node);
}

TEST(Embedded_descriptor, graph_json_roundtrip)
{
    const Embedded_descriptor_result result = make_embedded_descriptor("G/inline_node", shader_node());
    ASSERT_TRUE(result.embedded) << result.refusal;
    const json descriptors = json::array({embedded_descriptor_json(*result.embedded)});
    EXPECT_EQ(descriptors[0]["name"], "G/inline_node");

    // Through the text a graph JSON is saved as.
    const json read_back = json::parse(descriptors.dump());
    Embedded_descriptor_table table;
    ASSERT_EQ(table.read_json(read_back), "");
    ASSERT_EQ(table.get_entries().size(), 1u);
    const std::shared_ptr<const Embedded_descriptor> loaded = table.find("G/inline_node");
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->source, result.embedded->source);
    EXPECT_EQ(json::array({embedded_descriptor_json(*loaded)}), descriptors);

    const erhe::texgen::Node_descriptor& a = result.embedded->descriptor;
    const erhe::texgen::Node_descriptor& b = loaded->descriptor;
    EXPECT_EQ(a.name, b.name);
    EXPECT_EQ(a.label, b.label);
    EXPECT_EQ(a.global, b.global);
    EXPECT_EQ(a.code, b.code);
    EXPECT_EQ(a.instance, b.instance);
    EXPECT_EQ(a.includes, b.includes);
    ASSERT_EQ(a.inputs.size(), b.inputs.size());
    for (std::size_t i = 0; i < a.inputs.size(); ++i) {
        EXPECT_EQ(a.inputs[i].name, b.inputs[i].name);
        EXPECT_EQ(a.inputs[i].default_expression, b.inputs[i].default_expression);
    }
    ASSERT_EQ(a.parameters.size(), b.parameters.size());
    for (std::size_t i = 0; i < a.parameters.size(); ++i) {
        EXPECT_EQ(a.parameters[i].name, b.parameters[i].name);
        EXPECT_EQ(a.parameters[i].kind, b.parameters[i].kind);
    }
    ASSERT_EQ(a.outputs.size(), b.outputs.size());
    EXPECT_EQ(a.outputs[0].expression, b.outputs[0].expression);
}

TEST(Embedded_descriptor, table_names_and_refusals)
{
    const Embedded_descriptor_result first = make_embedded_descriptor("inline_node", shader_node());
    ASSERT_TRUE(first.embedded);
    Embedded_descriptor_table table;
    std::string refusal;
    EXPECT_EQ(table.add(first.embedded, refusal), first.embedded);

    // The same source under the same name is the held entry (a paste into the graph it was copied from).
    const Embedded_descriptor_result same = make_embedded_descriptor("inline_node", shader_node());
    EXPECT_EQ(table.add(same.embedded, refusal), first.embedded);
    EXPECT_TRUE(refusal.empty());

    // Another source under a held name is refused.
    json other_node = shader_node();
    other_node["shader_model"]["code"] = "";
    const Embedded_descriptor_result other = make_embedded_descriptor("inline_node", other_node);
    EXPECT_FALSE(table.add(other.embedded, refusal));
    EXPECT_NE(refusal.find("differs"), std::string::npos);
    EXPECT_EQ(table.get_entries().size(), 1u);

    // A refused array leaves the table as it was.
    json bad_entry = embedded_descriptor_json(*other.embedded);
    bad_entry["name"] = "second";
    bad_entry["shader_model"]["includes"] = json::array({"no_such_include"});
    const json descriptors = json::array({embedded_descriptor_json(*same.embedded), bad_entry});
    EXPECT_NE(table.read_json(descriptors).find("no_such_include"), std::string::npos);
    EXPECT_EQ(table.get_entries().size(), 1u);
    EXPECT_FALSE(table.find("second"));

    EXPECT_NE(table.read_json(json::object()).find("not an array"), std::string::npos);
    EXPECT_NE(table.read_json(json::array({json{{"shader_model", json::object()}}})).find("no name"), std::string::npos);
    const json too_many(json::array_t(embedded_descriptor_max_count + 1, json::object()));
    EXPECT_NE(table.read_json(too_many).find("over the limit"), std::string::npos);
}

} // anonymous namespace
} // namespace editor
