// Ports that grow (doc/editor/texture_graph.md "Ports that grow"): the generic template of a
// descriptor, its expansion at an arity, the slot map between arities and the embedded path.

#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "erhe_graph/node.hpp"
#include "erhe_texgen/compose_node.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace editor {
namespace {

using erhe::texgen::Node_descriptor;
using json = nlohmann::json;

[[nodiscard]] auto input_names(const Node_descriptor& descriptor) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const erhe::texgen::Input_descriptor& input : descriptor.inputs) {
        names.push_back(input.name);
    }
    return names;
}

[[nodiscard]] auto parameter_names(const Node_descriptor& descriptor) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const erhe::texgen::Parameter_descriptor& parameter : descriptor.parameters) {
        names.push_back(parameter.name);
    }
    return names;
}

[[nodiscard]] auto descriptor_at(const std::string& type_name, const std::size_t arity) -> const Node_descriptor*
{
    if (arity == 1) {
        return get_texture_node_descriptor(type_name);
    }
    const Texture_node_generic_info* generic_info = get_texture_node_generic_info(type_name);
    return ((generic_info != nullptr) && (arity <= generic_info->get_max_arity())) ? &generic_info->above_arity_1[arity - 2] : nullptr;
}

[[nodiscard]] auto composes(const Node_descriptor& descriptor) -> bool
{
    const erhe::texgen::Composer composer{};
    for (std::size_t output_index = 0, end = descriptor.outputs.size(); output_index < end; ++output_index) {
        const erhe::texgen::Compose_node node{descriptor, 1};
        const std::string fragment = composer.assemble_fragment(composer.compose(node, output_index));
        if (fragment.find("(error:") != std::string::npos) {
            return false;
        }
    }
    return true;
}

TEST(Generic_arity, code_repeats_for_blocks)
{
    EXPECT_EQ(erhe::texgen::expand_generic_code("n = #count;\n#for\nx#;\n#end\ny#;", 3), "n = 3;\n\nx1;\n\nx2;\n\nx3;\n\ny#;");
    EXPECT_EQ(erhe::texgen::expand_generic_code("#forA#,#end", 2), "A1,A2,");
    EXPECT_EQ(erhe::texgen::expand_generic_code("#for(#)", 2), "(1)(2)"); // no #end: the rest repeats
    EXPECT_EQ(erhe::texgen::expand_generic_code("no markers", 4), "no markers");
}

TEST(Generic_arity, blend_at_three_layers)
{
    const Node_descriptor* blend = descriptor_at("blend", 3);
    ASSERT_NE(blend, nullptr);
    EXPECT_EQ(input_names(*blend), (std::vector<std::string>{"b", "l1", "a1", "l2", "a2", "l3", "a3"}));
    EXPECT_EQ(parameter_names(*blend), (std::vector<std::string>{"blend_type1", "amount1", "blend_type2", "amount2", "blend_type3", "amount3"}));
    EXPECT_EQ(blend->parameters[4].label, "Blend mode");
    EXPECT_FLOAT_EQ(blend->parameters[5].default_float, 0.5f);
    EXPECT_NE(blend->code.find("$l3($uv)"), std::string::npos);
    EXPECT_NE(blend->code.find("$amount2*$a2($uv)"), std::string::npos);
    EXPECT_EQ(blend->code.find('#'), std::string::npos);
    EXPECT_TRUE(composes(*blend));
}

TEST(Generic_arity, arity_1_is_the_former_expansion)
{
    const Node_descriptor* blend = get_texture_node_descriptor("blend");
    ASSERT_NE(blend, nullptr);
    EXPECT_EQ(input_names(*blend), (std::vector<std::string>{"b", "l1", "a1"}));
    EXPECT_EQ(
        blend->code,
        "vec4 $(name_uv)_b = $b($uv);\n"
        "vec4 $(name_uv)_l;\n"
        "float $(name_uv)_a;\n"
        "\n"
        "$(name_uv)_l = $l1($uv);\n"
        "$(name_uv)_a = $amount1*$a1($uv);\n"
        "$(name_uv)_b = vec4(blend_$blend_type1($uv, $(name_uv)_l.rgb, $(name_uv)_b.rgb, $(name_uv)_a*$(name_uv)_l.a), min(1.0, $(name_uv)_b.a+$(name_uv)_a*$(name_uv)_l.a));\n"
        "\n"
    );
    const Node_descriptor* color_pick = get_texture_node_descriptor("color_pick");
    ASSERT_NE(color_pick, nullptr);
    EXPECT_EQ(color_pick->parameters[0].name, "color1");
    EXPECT_EQ(color_pick->parameters[0].label, "Color 1");
    const Node_descriptor* smooth = get_texture_node_descriptor("sdsmoothboolean_v");
    ASSERT_NE(smooth, nullptr);
    EXPECT_EQ(smooth->parameters[1].label, "Smoothness1");
    EXPECT_FLOAT_EQ(smooth->parameters[1].default_float, 0.15f); // the instance value of index 1
}

TEST(Generic_arity, registered_expansions_hold_no_markers_and_compose)
{
    std::vector<std::string> generic_types;
    for (const Node_descriptor* descriptor : all_texture_node_descriptors()) {
        const Texture_node_generic_info* generic_info = get_texture_node_generic_info(descriptor->name);
        const std::size_t max_arity = (generic_info != nullptr) ? generic_info->get_max_arity() : 1;
        if (max_arity > 1) {
            generic_types.push_back(descriptor->name);
        }
        for (std::size_t arity = 1; arity <= max_arity; ++arity) {
            const Node_descriptor* expanded = descriptor_at(descriptor->name, arity);
            ASSERT_NE(expanded, nullptr);
            EXPECT_FALSE(expanded->is_generic()) << descriptor->name << " at " << arity;
            EXPECT_EQ(expanded->code.find("#for"), std::string::npos) << descriptor->name << " at " << arity;
            EXPECT_LE(expanded->inputs.size(),  erhe::graph::max_pin_count) << descriptor->name << " at " << arity;
            EXPECT_LE(expanded->outputs.size(), erhe::graph::max_pin_count) << descriptor->name << " at " << arity;
            if (max_arity > 1) {
                EXPECT_TRUE(composes(*expanded)) << descriptor->name << " at " << arity;
            }
        }
    }
    EXPECT_EQ(
        generic_types,
        (std::vector<std::string>{
            "blend", "color_pick", "normal_blend2", "sdboolean_v", "sdsmoothboolean_v", "sdtranslate", "sdrotate", "sdscale", "sdscalexy", "mwf_mix", "mwf_mix_maps",
            "kaleidoscope_legacy"
        })
    );
    for (const std::string& failure : check_texture_node_descriptors()) {
        ADD_FAILURE() << failure;
    }
}

TEST(Generic_arity, max_arity_follows_the_pin_capacity)
{
    const auto max_arity_of = [](const char* type_name) -> std::size_t {
        const Texture_node_generic_info* generic_info = get_texture_node_generic_info(type_name);
        return (generic_info != nullptr) ? generic_info->get_max_arity() : 1;
    };
    static_assert(erhe::texgen::max_generic_arity == 16);
    static_assert(erhe::graph::max_pin_count == 32);
    EXPECT_EQ(max_arity_of("blend"),        15); // 1 + 2 * 15 inputs
    EXPECT_EQ(max_arity_of("normal_blend2"), 15);
    EXPECT_EQ(max_arity_of("mwf_mix"),      6);  // 5 * 6 inputs
    EXPECT_EQ(max_arity_of("sdboolean_v"),  16);
    EXPECT_EQ(max_arity_of("mwf_mix_maps"), 16);
    EXPECT_EQ(max_arity_of("color_pick"),   16); // one output per index
    EXPECT_EQ(max_arity_of("perlin"),       1);
}

TEST(Generic_arity, slot_map_between_arities)
{
    // blend: b, then l#, a# repeated; inputs [b, l1, a1, l2, a2, l3, a3] at 3.
    const erhe::texgen::Generic_range range{.first = 1, .count = 2};
    EXPECT_EQ(range.map_slot(0, 3, 1), std::optional<std::size_t>{0});
    EXPECT_EQ(range.map_slot(3, 3, 2), std::optional<std::size_t>{3});
    EXPECT_EQ(range.map_slot(5, 3, 2), std::nullopt);
    EXPECT_EQ(range.map_slot(6, 3, 2), std::nullopt);
    EXPECT_EQ(range.map_slot(2, 1, 4), std::optional<std::size_t>{2});
    // A template [x, y#, z]: z follows the repeats.
    const erhe::texgen::Generic_range middle{.first = 1, .count = 1};
    EXPECT_EQ(middle.map_slot(3, 2, 4), std::optional<std::size_t>{5});
    EXPECT_EQ(middle.map_slot(5, 4, 1), std::optional<std::size_t>{2});
    const erhe::texgen::Generic_range none{};
    EXPECT_EQ(none.map_slot(4, 1, 3), std::optional<std::size_t>{4});
}

TEST(Generic_arity, layout_by_name_and_expression)
{
    Node_descriptor generic_template{};
    generic_template.inputs     = {{.name = "x"}, {.name = "y#"}, {.name = "z"}};
    generic_template.parameters = {{.name = "p"}, {.name = "q#", .label = "Q #"}};
    generic_template.outputs    = {{.expression = "$y#($uv)"}, {.expression = "$x($uv)"}};
    generic_template.code       = "#for\nfloat v# = $q#;\n#end";
    const erhe::texgen::Generic_layout layout = erhe::texgen::get_generic_layout(generic_template);
    EXPECT_EQ(layout.inputs.first, 1u);
    EXPECT_EQ(layout.inputs.count, 1u);
    EXPECT_EQ(layout.parameters.first, 1u);
    EXPECT_EQ(layout.outputs.count, 1u);
    const Node_descriptor expanded = erhe::texgen::expand_generic(generic_template, 2);
    EXPECT_EQ(input_names(expanded), (std::vector<std::string>{"x", "y1", "y2", "z"}));
    EXPECT_EQ(expanded.parameters[2].label, "Q 2");
    ASSERT_EQ(expanded.outputs.size(), 3u);
    EXPECT_EQ(expanded.outputs[1].expression, "$y2($uv)");
    EXPECT_EQ(expanded.code, "\nfloat v1 = $q1;\n\nfloat v2 = $q2;\n");
    // Two runs of '#' items are no generic layout (gen_shader.gd "incorrect generic inputs").
    generic_template.inputs.push_back({.name = "w#"});
    EXPECT_EQ(erhe::texgen::get_generic_layout(generic_template).inputs.count, 0u);
}

auto generic_shader_node(const json& inputs) -> json
{
    json node = json::parse(R"json({
        "name": "node_1",
        "type": "shader",
        "parameters": {"k1": 0.25},
        "shader_model": {
            "name": "Layers",
            "code": "float $(name_uv)_v = 0.0;\n#for\n$(name_uv)_v += $k# * $in#($uv);\n#end",
            "outputs": [{"f": "$(name_uv)_v", "type": "f"}],
            "parameters": [{"name": "k#", "label": "", "shortdesc": "Weight #", "type": "float", "default": 1.0, "min": 0, "max": 1, "step": 0.01}]
        }
    })json");
    node["shader_model"]["inputs"] = inputs;
    return node;
}

TEST(Generic_arity, embedded_descriptor_keeps_the_template)
{
    const Embedded_descriptor_result result = make_embedded_descriptor("layers", generic_shader_node(json::parse(R"([{"name": "in#", "type": "f", "default": "0.0"}])")));
    ASSERT_TRUE(result.embedded) << result.refusal;
    const Embedded_descriptor& embedded = *result.embedded;
    EXPECT_EQ(input_names(embedded.descriptor), (std::vector<std::string>{"in1"}));
    EXPECT_EQ(embedded.descriptor.parameters[0].label, "Weight 1");
    EXPECT_FLOAT_EQ(embedded.descriptor.parameters[0].default_float, 0.25f);
    ASSERT_TRUE(embedded.generic_template.has_value());
    EXPECT_EQ(texture_node_max_arity(embedded.generic_template.value()), erhe::texgen::max_generic_arity); // 16 inputs fit
    const Node_descriptor at_3 = erhe::texgen::expand_generic(embedded.generic_template.value(), 3);
    EXPECT_EQ(input_names(at_3), (std::vector<std::string>{"in1", "in2", "in3"}));
    EXPECT_EQ(parameter_names(at_3), (std::vector<std::string>{"k1", "k2", "k3"}));
    EXPECT_NE(at_3.code.find("$k3 * $in3($uv)"), std::string::npos);
    EXPECT_TRUE(composes(at_3));
    // The saved form is the shader_model, so the template survives a save and load.
    const json saved = embedded_descriptor_json(embedded);
    const Embedded_descriptor_result loaded = make_embedded_descriptor("layers", saved);
    ASSERT_TRUE(loaded.embedded) << loaded.refusal;
    EXPECT_TRUE(loaded.embedded->generic_template.has_value());

    const Embedded_descriptor_result plain = make_embedded_descriptor("plain", generic_shader_node(json::parse(R"([{"name": "in", "type": "f", "default": "0.0"}])")));
    ASSERT_TRUE(plain.embedded) << plain.refusal;
    EXPECT_TRUE(plain.embedded->generic_template.has_value()); // the parameter k# repeats
}

TEST(Generic_arity, embedded_names_of_a_larger_arity_are_checked)
{
    // From arity 11 on "a#" and "a1#" both name a11; arity 1 has no clash.
    const Embedded_descriptor_result result = make_embedded_descriptor(
        "clash",
        generic_shader_node(json::parse(R"([{"name": "a#", "type": "f", "default": "0.0"}, {"name": "a1#", "type": "f", "default": "0.0"}])"))
    );
    EXPECT_FALSE(result.embedded);
    EXPECT_NE(result.refusal.find("a11"), std::string::npos) << result.refusal;
}

TEST(Generic_arity, embedded_glsl_limit_is_measured_on_the_largest_expansion)
{
    // A 8 KB #for block is 8 KB in the template and 128 KB at arity 16.
    json node = generic_shader_node(json::parse(R"([{"name": "in#", "type": "f", "default": "0.0"}])"));
    node["shader_model"]["code"] = "float $(name_uv)_v = 0.0;\n#for\n$(name_uv)_v += $k# * $in#($uv); // " + std::string(8 * 1024, 'x') + "\n#end";
    const Embedded_descriptor_result result = make_embedded_descriptor("big", node);
    EXPECT_FALSE(result.embedded);
    EXPECT_NE(result.refusal.find("bytes of GLSL"), std::string::npos) << result.refusal;
}

TEST(Generic_arity, arity_is_a_reserved_parameter_name)
{
    json node = generic_shader_node(json::parse(R"([{"name": "in#", "type": "f", "default": "0.0"}])"));
    node["shader_model"]["parameters"].push_back(json::parse(R"({"name": "arity", "label": "", "type": "float", "default": 1.0, "min": 0, "max": 1, "step": 0.01})"));
    const Embedded_descriptor_result result = make_embedded_descriptor("reserved", node);
    EXPECT_FALSE(result.embedded);
    EXPECT_NE(result.refusal.find("'arity' is reserved"), std::string::npos) << result.refusal;
    // Nor does a registered descriptor, at any arity, have one: the node saves its arity under that key.
    for (const Node_descriptor* descriptor : all_texture_node_descriptors()) {
        const std::vector<std::string> names = parameter_names(*descriptor);
        EXPECT_EQ(std::count(names.begin(), names.end(), "arity"), 0) << descriptor->name;
    }
    for (const Node_descriptor* descriptor : all_texture_node_descriptors_above_arity_1()) {
        const std::vector<std::string> names = parameter_names(*descriptor);
        EXPECT_EQ(std::count(names.begin(), names.end(), "arity"), 0) << descriptor->name;
    }
}

} // namespace
} // namespace editor
