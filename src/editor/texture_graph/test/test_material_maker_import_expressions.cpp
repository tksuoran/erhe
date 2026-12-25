#include "material_maker_import_test_support.hpp"

#include "texture_graph/material_maker_expression.hpp"

// Parameter formulas of the Material Maker import (doc/plans/material_maker_import_groups.md G9).

namespace editor {
namespace {

auto no_variables() -> Material_maker_variable_text
{
    return [](const std::string& name, std::string& out_error) -> std::optional<std::string> {
        out_error = "unexpected $" + name;
        return std::nullopt;
    };
}

auto expressions_of(const nlohmann::json& parameters) -> nlohmann::json
{
    return parameters.value("expressions", nlohmann::json::object());
}

auto find_type_prefix(const nlohmann::json& graph, const std::string& prefix) -> int
{
    const nlohmann::json& nodes = graph.at("nodes");
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].at("type").get<std::string>().starts_with(prefix)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

auto find_descriptor(const nlohmann::json& graph, const std::string& name) -> const nlohmann::json*
{
    if (!graph.contains("descriptors")) {
        return nullptr;
    }
    for (const nlohmann::json& entry : graph.at("descriptors")) {
        if (entry.at("name") == name) {
            return &entry;
        }
    }
    return nullptr;
}

auto group_asset(const nlohmann::json& graph, const std::string& name) -> const nlohmann::json*
{
    for (const nlohmann::json& entry : graph.at("groups")) {
        if (entry.at("name") == name) {
            return &entry.at("asset");
        }
    }
    return nullptr;
}

// An inline graph "g" with the named parameter scaleX (default 0.2, this instance 0.5) and an inner node.
auto graph_with_inner(const std::string& inner_node) -> std::string
{
    return R"json({"nodes": [
        {"name": "g", "type": "graph", "label": "Scaled", "parameters": {"scaleX": 0.5}, "nodes": [
            {"name": "gen_parameters", "type": "remote", "parameters": {"scaleX": 0.2},
             "widgets": [{"name": "scaleX", "label": "Scale X", "type": "named_parameter", "default": 0.2, "min": 0, "max": 1}]},
            {"name": "gen_outputs", "type": "ios", "ports": [{"name": "out", "type": "f"}]},
            )json" + inner_node + R"json(
        ], "connections": [{"from": "n", "from_port": 0, "to": "gen_outputs", "to_port": 0}]}
    ], "connections": []})json";
}

} // anonymous namespace

TEST(Material_maker_import_expressions, replace_rnd_follows_gen_shader)
{
    // The second call sits at position 31 of the text the first replacement made; identical calls share an offset.
    EXPECT_EQ(material_maker_replace_rnd("$rnd(0,1)+$rnd(0,2)", 0), "param_rnd(0,1, $seed+0.500000)+param_rnd(0,2, $seed+0.297981)");
    EXPECT_EQ(material_maker_replace_rnd("$rnd(0,1)*$rnd(0,1)", 0), "param_rnd(0,1, $seed+0.500000)*param_rnd(0,1, $seed+0.500000)");
    EXPECT_EQ(material_maker_replace_rnd("$rnd(0,1)", 17), "param_rnd(0,1, $seed+0.019301)");
    // replace_rndi() adds the parameter's offset outside sin().
    EXPECT_EQ(material_maker_replace_rnd("$rndi(1,6)", 34), "param_rndi(1,6, $seed+34.000000)");
}

TEST(Material_maker_import_expressions, rndi_negative_offset_is_exact)
{
    // replace_rndi() at position 6: sin(6) + 0 = -0.279415, written "$seed+-0.279415".
    const std::string replaced = material_maker_replace_rnd("1.0 + $rndi(1,6)", 0);
    EXPECT_EQ(replaced, "1.0 + param_rndi(1,6, $seed+-0.279415)");
    const Material_maker_variable_text seed = [](const std::string& name, std::string& out_error) -> std::optional<std::string> {
        if (name == "seed") {
            return std::string{"{seed}"};
        }
        out_error = "unexpected $" + name;
        return std::nullopt;
    };
    std::string error;
    EXPECT_EQ(
        translate_material_maker_formula(replaced, seed, error),
        "1.0 + rndi(1, 6, {seed} + " + material_maker_formula_number(static_cast<double>(-0.279415f)) + ")"
    ) << error;
}

TEST(Material_maker_import_expressions, integer_subexpressions_divide_as_glsl_ints)
{
    std::string error;
    EXPECT_EQ(translate_material_maker_formula("-1/2", no_variables(), error), "0") << error;
    EXPECT_EQ(translate_material_maker_formula("2*3/4", no_variables(), error), "1") << error;
    EXPECT_EQ(translate_material_maker_formula("(1+1)/2", no_variables(), error), "1") << error;
    EXPECT_EQ(translate_material_maker_formula("-7/2 + 0.5", no_variables(), error), "(-3) + 0.5") << error;
    EXPECT_EQ(translate_material_maker_formula("2*3/4.0", no_variables(), error), "2 * 3 / 4.0") << error;
    EXPECT_TRUE(translate_material_maker_formula("1/(2-2)", no_variables(), error).empty());
    EXPECT_NE(error.find("division by zero"), std::string::npos) << error;
}

TEST(Material_maker_import_expressions, function_mapping)
{
    std::string error;
    EXPECT_EQ(translate_material_maker_formula("fract(3.7) + mix(0.0, 10.0, 0.25)", no_variables(), error), "frac(3.7) + lerp(0.0, 10.0, 0.25)");
    EXPECT_EQ(translate_material_maker_formula("mod(-1.0, 3.0)", no_variables(), error), "(-1.0) - 3.0 * floor((-1.0) / 3.0)");
    EXPECT_EQ(translate_material_maker_formula("2.0 > 1.0 ? 3.0 : 4.0", no_variables(), error), "select(gt(2.0, 1.0), 3.0, 4.0)");
    EXPECT_EQ(translate_material_maker_formula("!(1.0 == 2.0) && radians(180.0) != 0.0", no_variables(), error), "and(not(eq(1.0, 2.0)), ne(rad(180.0), 0.0))");
    EXPECT_EQ(translate_material_maker_formula("log2(8.0) * (1.0 + 2.0)", no_variables(), error), "ln(8.0) / ln(2) * (1.0 + 2.0)");
    EXPECT_EQ(translate_material_maker_formula("1/2 + 3.0/2", no_variables(), error), "0 + 3.0 / 2"); // GLSL integer division
    EXPECT_EQ(translate_material_maker_formula("atan(1.0, 2.0) - -PI", no_variables(), error), "atan2(1.0, 2.0) - -pi");
    EXPECT_TRUE(translate_material_maker_formula("length(2.0)", no_variables(), error).empty());
    EXPECT_NE(error.find("'length' has no counterpart"), std::string::npos) << error;
    EXPECT_TRUE(translate_material_maker_formula("1.0 \xc3\xa4 2.0", no_variables(), error).empty());
    EXPECT_NE(error.find("'\xc3\xa4' has no counterpart"), std::string::npos) << error; // the whole character
    EXPECT_TRUE(translate_material_maker_formula("$uv.x", [](const std::string&, std::string&) -> std::optional<std::string> { return "{x}"; }, error).empty());

    // Through the import: a mapped formula is an expression; an unmapped one is listed by node and parameter.
    const Material_maker_import_result result = import_json(R"json({"nodes": [
        {"name": "p", "type": "perlin", "parameters": {"scale_x": "floor(fract(1.75) * 8.0)", "scale_y": "length(2.0)"}}
    ]})json");
    const int perlin = find_node(result.texture_graph, "perlin", 0, 0);
    ASSERT_GE(perlin, 0);
    const nlohmann::json& parameters = parameters_of(result.texture_graph, perlin);
    EXPECT_EQ(expressions_of(parameters).at("scale_x"), "floor(frac(1.75) * 8.0)");
    EXPECT_EQ(parameters.at("scale_x"), 6.0);
    EXPECT_FALSE(expressions_of(parameters).contains("scale_y"));
    EXPECT_TRUE(has_dropped(result.report, "p", "scale_y", "has no counterpart"));
    EXPECT_EQ(result.report.to_json().at("approximate").at(0).at("expression"), "length(2.0)");
    EXPECT_FALSE(result.report.is_complete());
}

TEST(Material_maker_import_expressions, constant_stays_a_formula)
{
    const Material_maker_import_result result = import_json(R"json({"nodes": [
        {"name": "p", "type": "perlin", "parameters": {"scale_x": "1.0/16.0", "scale_y": 3}}
    ]})json");
    const int perlin = find_node(result.texture_graph, "perlin", 0, 0);
    ASSERT_GE(perlin, 0);
    const nlohmann::json& parameters = parameters_of(result.texture_graph, perlin);
    EXPECT_EQ(expressions_of(parameters).at("scale_x"), "1.0 / 16.0");
    EXPECT_EQ(parameters.at("scale_x"), 0.0625);
    EXPECT_EQ(parameters.at("scale_y"), 3.0);
    EXPECT_TRUE(result.report.is_complete());
    expect_loadable(result.texture_graph, "constant");
}

TEST(Material_maker_import_expressions, flattened_and_root_references_take_the_value)
{
    // A named parameter of the root is replaced by its value.
    const Material_maker_import_result root = import_json(R"json({"nodes": [
        {"name": "remote", "type": "remote", "parameters": {"tx": 8},
         "widgets": [{"name": "tx", "label": "Tx", "type": "named_parameter", "default": 4, "min": 1, "max": 32}]},
        {"name": "p", "type": "perlin", "parameters": {"scale_x": "1.0/$tx"}}
    ]})json");
    const int perlin = find_node(root.texture_graph, "perlin", 0, 0);
    ASSERT_GE(perlin, 0);
    EXPECT_EQ(expressions_of(parameters_of(root.texture_graph, perlin)).at("scale_x"), "1.0 / 8");
    EXPECT_EQ(parameters_of(root.texture_graph, perlin).at("scale_x"), 0.125);

    // A named parameter of a flattened graph: the instance's value.
    const Material_maker_import_result flattened = import_flattened_json(graph_with_inner(R"json({"name": "n", "type": "perlin", "parameters": {"scale_x": "2.0*$scaleX"}})json"));
    const int inner = find_node(flattened.texture_graph, "perlin", 0, 0);
    ASSERT_GE(inner, 0);
    EXPECT_EQ(expressions_of(parameters_of(flattened.texture_graph, inner)).at("scale_x"), "2.0 * 0.5");
    EXPECT_EQ(parameters_of(flattened.texture_graph, inner).at("scale_x"), 1.0);
    EXPECT_TRUE(flattened.report.is_complete());
}

TEST(Material_maker_import_expressions, kept_group_reference)
{
    const Material_maker_import_result result = import_json(graph_with_inner(R"json({"name": "n", "type": "perlin", "parameters": {"scale_x": "2.0*$scaleX"}})json"));
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_EQ(result.report.group_count, 1u);
    const nlohmann::json& graph = result.texture_graph;
    const std::string group_type = graph.at("nodes").at(0).at("type").get<std::string>();
    const nlohmann::json* asset = group_asset(graph, group_type);
    ASSERT_NE(asset, nullptr);
    const int inner = find_node(*asset, "perlin", 0, 0);
    ASSERT_GE(inner, 0);
    EXPECT_EQ(expressions_of(parameters_of(*asset, inner)).at("scale_x"), "2.0 * {../scaleX}");
    EXPECT_FLOAT_EQ(parameters_of(*asset, inner).at("scale_x").get<float>(), 0.4f); // the asset holds the default 0.2
    EXPECT_EQ(parameters_of(graph, 0).at("scaleX"), 0.5);
    EXPECT_TRUE(result.report.is_complete());
    expect_loadable(graph, "kept group reference");
}

TEST(Material_maker_import_expressions, rnd_matches_material_makers_glsl)
{
    // perlin's scale_y is its second float parameter: rnd_offset 17, so the offset is sin(0 + 17) * 0.5 + 0.5 = 0.019301.
    // The value is param_rnd(2, 8, 0.25 + 0.019301) computed from shader_functions.tres in float32:
    // 2 + 6 * fract(cos(mod(dot(vec2(s), vec2(13.9898, 8.141)), 3.14)) * 43758.5) = 7.90625.
    const Material_maker_import_result result = import_json(R"json({"nodes": [
        {"name": "p", "type": "perlin", "seed": 0.25, "parameters": {"scale_y": "$rnd(2, 8)", "scale_x": "$rnd(0, 1) + $rnd(0, 1)"}}
    ]})json");
    const int perlin = find_node(result.texture_graph, "perlin", 0, 0);
    ASSERT_GE(perlin, 0);
    const nlohmann::json& parameters = parameters_of(result.texture_graph, perlin);
    EXPECT_EQ(expressions_of(parameters).at("scale_y"), "rnd(2, 8, {seed} + 0.019300999119877815)");
    EXPECT_EQ(parameters.at("scale_y").get<float>(), 7.90625f);
    // Identical calls take the first one's offset (rnd_offset 0, position 0): 0.5, rand 0.80078125 at seed 0.25.
    EXPECT_EQ(expressions_of(parameters).at("scale_x"), "rnd(0, 1, {seed} + 0.5) + rnd(0, 1, {seed} + 0.5)");
    EXPECT_EQ(parameters.at("scale_x").get<float>(), 2.0f * 0.80078125f);
    EXPECT_TRUE(result.report.is_complete());
}

TEST(Material_maker_import_expressions, uv_and_time_make_descriptors)
{
    // $uv: math's default_in2 goes into the GLSL of an embedded descriptor of math's model.
    const Material_maker_import_result uv = import_json(R"json({"nodes": [
        {"name": "m", "type": "math", "parameters": {"default_in1": 0.5, "default_in2": "$uv.y", "op": 2, "clamp": false}}
    ]})json");
    const int math = find_type_prefix(uv.texture_graph, "mm_expr_");
    ASSERT_GE(math, 0);
    const std::string math_type = uv.texture_graph.at("nodes").at(static_cast<std::size_t>(math)).at("type").get<std::string>();
    const nlohmann::json* math_descriptor = find_descriptor(uv.texture_graph, math_type);
    ASSERT_NE(math_descriptor, nullptr);
    const std::string model = math_descriptor->at("shader_model").dump();
    EXPECT_NE(model.find("($uv.y)"), std::string::npos);
    EXPECT_EQ(model.find("$default_in2"), std::string::npos);
    EXPECT_EQ(parameters_of(uv.texture_graph, math).at("default_in1"), 0.5);
    EXPECT_EQ(parameters_of(uv.texture_graph, math).at("op"), 2);
    EXPECT_TRUE(uv.report.is_complete());
    expect_loadable(uv.texture_graph, "uv");

    // $time with $rnd and a root named parameter: param_rnd as gen_shader.gd writes it, the name a float parameter.
    const Material_maker_import_result time = import_json(R"json({"nodes": [
        {"name": "remote", "type": "remote", "parameters": {"speed": 2},
         "widgets": [{"name": "speed", "label": "Speed", "type": "named_parameter", "default": 1, "min": 0, "max": 4}]},
        {"name": "u", "type": "uniform_greyscale", "parameters": {"color": "fract($time*$speed+$rnd(0,1))"}}
    ]})json");
    const int uniform = find_type_prefix(time.texture_graph, "mm_expr_");
    ASSERT_GE(uniform, 0);
    const std::string uniform_type = time.texture_graph.at("nodes").at(static_cast<std::size_t>(uniform)).at("type").get<std::string>();
    const nlohmann::json* uniform_descriptor = find_descriptor(time.texture_graph, uniform_type);
    ASSERT_NE(uniform_descriptor, nullptr);
    // $rnd( sits at position 19: offset sin(19) * 0.5 + 0.5.
    EXPECT_NE(uniform_descriptor->at("shader_model").dump().find("(fract($time*$speed+param_rnd(0,1, $seed+0.574939)))"), std::string::npos) << uniform_descriptor->dump();
    EXPECT_EQ(parameters_of(time.texture_graph, uniform).at("speed"), 2.0);
    EXPECT_TRUE(parameters_of(time.texture_graph, uniform).contains("seed"));
    EXPECT_TRUE(time.report.is_complete());
    expect_loadable(time.texture_graph, "time");
}

TEST(Material_maker_import_expressions, kept_group_uv_formula_targets_the_group_parameter)
{
    const Material_maker_import_result result = import_json(graph_with_inner(
        R"json({"name": "n", "type": "math", "parameters": {"default_in1": "$uv.x*$scaleX", "default_in2": 1, "op": 2}})json"
    ));
    const nlohmann::json& graph = result.texture_graph;
    const std::string group_type = graph.at("nodes").at(0).at("type").get<std::string>();
    const nlohmann::json* asset = group_asset(graph, group_type);
    ASSERT_NE(asset, nullptr);
    const int inner = find_type_prefix(*asset, "mm_expr_");
    ASSERT_GE(inner, 0);
    EXPECT_FLOAT_EQ(parameters_of(*asset, inner).at("scaleX").get<float>(), 0.2f);
    bool targeted = false;
    for (const nlohmann::json& parameter : asset->at("parameters")) {
        if (parameter.at("name") == "scaleX") {
            for (const nlohmann::json& target : parameter.at("targets")) {
                targeted = targeted || ((target.at("node") == inner) && (target.at("parameter") == "scaleX"));
            }
        }
    }
    EXPECT_TRUE(targeted);
    EXPECT_TRUE(result.report.is_complete());
    expect_loadable(graph, "kept group uv");
}

TEST(Material_maker_import_expressions, inline_shader_formula_goes_into_glsl)
{
    const Material_maker_import_result result = import_json(R"json({"nodes": [
        {"name": "remote", "type": "remote", "parameters": {"k": 3},
         "widgets": [{"name": "k", "label": "K", "type": "named_parameter", "default": 1, "min": 0, "max": 4}]},
        {"name": "s", "type": "shader", "parameters": {"a": "$k*2.0"},
         "shader_model": {"name": "Inline", "inputs": [], "outputs": [{"f": "$a*$uv.x", "type": "f"}],
                          "parameters": [{"name": "a", "type": "float", "default": 1, "min": 0, "max": 4, "step": 0.1}]}}
    ]})json");
    const int shader = find_type_prefix(result.texture_graph, "mm_expr_");
    ASSERT_GE(shader, 0);
    const std::string type = result.texture_graph.at("nodes").at(static_cast<std::size_t>(shader)).at("type").get<std::string>();
    const nlohmann::json* descriptor = find_descriptor(result.texture_graph, type);
    ASSERT_NE(descriptor, nullptr);
    EXPECT_NE(descriptor->at("shader_model").dump().find("($k*2.0)*$uv.x"), std::string::npos);
    EXPECT_EQ(parameters_of(result.texture_graph, shader).at("k"), 3.0);
    EXPECT_FALSE(parameters_of(result.texture_graph, shader).contains("a"));
    EXPECT_TRUE(result.report.is_complete());
    expect_loadable(result.texture_graph, "inline");
}

TEST(Material_maker_import_expressions, formulas_doubling_in_glsl_are_refused)
{
    // a<i> = "$a<i+1>+$a<i+1>": the substitution doubles per parameter, 2^40 copies of a39 unbounded.
    constexpr int count = 40;
    nlohmann::json parameters       = nlohmann::json::object();
    nlohmann::json model_parameters = nlohmann::json::array();
    for (int i = 0; i < count; ++i) {
        const std::string name = fmt::format("a{}", i);
        parameters[name] = (i + 1 < count) ? fmt::format("$a{0}+$a{0}", i + 1) : std::string{"$uv.x"};
        model_parameters.push_back({{"name", name}, {"type", "float"}, {"default", 1}, {"min", 0}, {"max", 4}, {"step", 0.1}});
    }
    const nlohmann::json root = {{"nodes", nlohmann::json::array({
        {{"name", "s"}, {"type", "shader"}, {"parameters", parameters},
         {"shader_model", {{"name", "Doubling"}, {"inputs", nlohmann::json::array()},
                           {"outputs", nlohmann::json::array({{{"f", "$a0"}, {"type", "f"}}})},
                           {"parameters", model_parameters}}}}
    })}};
    const Material_maker_import_result result = import_json(root.dump());
    EXPECT_EQ(find_type_prefix(result.texture_graph, "mm_expr_"), -1);
    EXPECT_TRUE(has_dropped(result.report, "s", "a0", "exceed"));
    EXPECT_FALSE(result.report.is_complete());
}

TEST(Material_maker_import_expressions, iterations_formula_takes_its_value)
{
    // gen_iterate_buffer.gd reads iterations with calculate_float_parameter(): the named values substituted, then evaluated.
    const Material_maker_import_result result = import_json(R"json({"nodes": [
        {"name": "remote", "type": "remote", "parameters": {"n": 3},
         "widgets": [{"name": "n", "label": "N", "type": "named_parameter", "default": 1, "min": 0, "max": 10}]},
        {"name": "i", "type": "iterate_buffer", "parameters": {"size": 8, "iterations": "$n*2+1"}},
        {"name": "j", "type": "iterate_buffer", "parameters": {"size": 8, "iterations": "$rnd(1, 4)"}}
    ]})json");
    std::vector<int> iterations;
    for (const nlohmann::json& node : result.texture_graph.at("nodes")) {
        if (node.at("type") == "iterate_end") {
            iterations.push_back(node.at("parameters").at("iterations").get<int>());
        }
    }
    ASSERT_EQ(iterations.size(), 2u);
    EXPECT_EQ(iterations[0], 7);
    EXPECT_EQ(iterations[1], 5); // untranslated: erhe's default
    EXPECT_FALSE(has_dropped(result.report, "i", "iterations", ""));
    EXPECT_TRUE(has_dropped(result.report, "j", "iterations", "rnd"));
}

TEST(Material_maker_import_expressions, flatten_applies_linked_control_values)
{
    // gen_remote.gd writes a linked_control's value to its targets at load; the stored inner value 0.3 is replaced.
    const std::string graph = R"json({"nodes": [
        {"name": "g", "type": "graph", "parameters": {"amount": 0.7}, "nodes": [
            {"name": "gen_parameters", "type": "remote", "parameters": {"amount": 0.6},
             "widgets": [{"name": "amount", "label": "Amount", "type": "linked_control", "linked_widgets": [{"node": "n", "widget": "persistence"}]}]},
            {"name": "gen_outputs", "type": "ios", "ports": [{"name": "out", "type": "f"}]},
            {"name": "n", "type": "perlin", "parameters": {"persistence": 0.3}}
        ], "connections": [{"from": "n", "from_port": 0, "to": "gen_outputs", "to_port": 0}]}
    ], "connections": []})json";
    const Material_maker_import_result flattened = import_flattened_json(graph);
    const int perlin = find_node(flattened.texture_graph, "perlin", 0, 0);
    ASSERT_GE(perlin, 0);
    EXPECT_FLOAT_EQ(parameters_of(flattened.texture_graph, perlin).at("persistence").get<float>(), 0.7f);
    const Material_maker_import_result kept = import_json(graph);
    EXPECT_FLOAT_EQ(parameters_of(kept.texture_graph, 0).at("amount").get<float>(), 0.7f);
}

TEST(Material_maker_import_expressions, fixture_imports_complete)
{
    const Material_maker_import_result result = import_fixture("expressions.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_TRUE(result.report.is_complete()) << result.report.to_json().dump();
    const int perlin = find_node(result.texture_graph, "perlin", -200, -100);
    ASSERT_GE(perlin, 0);
    const nlohmann::json expressions = expressions_of(parameters_of(result.texture_graph, perlin));
    EXPECT_EQ(expressions.at("scale_x"), "8 / 2.0");
    EXPECT_EQ(expressions.at("persistence"), "1.0 / 2.0");
    EXPECT_EQ(expressions.at("scale_y"), "rnd(2, 8, {seed} + 0.019300999119877815)");
    EXPECT_EQ(parameters_of(result.texture_graph, perlin).at("scale_y").get<float>(), 7.90625f);
    expect_loadable(result.texture_graph, "expressions.ptex");
}

} // namespace editor
