#include "material_maker_import_test_support.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace editor {

TEST(Material_maker_import, identity_map)
{
    const Material_maker_import_result result = import_fixture("basic.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    expect_loadable(graph, "basic");
    EXPECT_TRUE(result.geometry_graph.is_null());

    const int perlin = find_node(graph, "perlin", -400, -100);
    ASSERT_GE(perlin, 0);
    const nlohmann::json& perlin_parameters = parameters_of(graph, perlin);
    EXPECT_EQ(perlin_parameters.at("iterations"), 3.0);
    EXPECT_EQ(perlin_parameters.at("persistence"), 0.5);
    EXPECT_EQ(perlin_parameters.at("seed"), 0.5); // seed_int / 2^32
    EXPECT_EQ(perlin_parameters.at("scale_y"), 7.0); // "$scale" reads the remote's value
    const erhe::texgen::Parameter_descriptor* scale_x = descriptor_parameter("perlin", "scale_x");
    ASSERT_NE(scale_x, nullptr);
    EXPECT_GT(1000000.0f, scale_x->max_value);
    EXPECT_EQ(perlin_parameters.at("scale_x").get<float>(), 1000000.0f); // a slider range is not a limit: kept, no note
    EXPECT_FALSE(has_note(result.report, "perlin", "scale_x"));

    const int colorize = find_node(graph, "colorize", -200, -100);
    ASSERT_GE(colorize, 0);
    const nlohmann::json& gradient = parameters_of(graph, colorize).at("gradient");
    EXPECT_EQ(gradient.at("interpolation"), 2);
    ASSERT_EQ(gradient.at("stops").size(), 2u);
    EXPECT_EQ(gradient.at("stops")[1].at("pos"), 1.0);
    EXPECT_EQ(gradient.at("stops")[1].at("color"), nlohmann::json::array({0.25, 0.5, 1.0, 1.0}));
    EXPECT_TRUE(has_link(graph, perlin, 0, colorize, 0));

    const int uniform = find_node(graph, "uniform", -200, 0);
    ASSERT_GE(uniform, 0);
    EXPECT_EQ(parameters_of(graph, uniform).at("color"), nlohmann::json::array({0.1, 0.2, 0.3, 1.0}));

    // comment and remote are dropped without a note.
    EXPECT_EQ(find_left_out(result.report, "comment"), nullptr);
    EXPECT_EQ(find_left_out(result.report, "remote"), nullptr);
    EXPECT_EQ(count_type(graph, "comment"), 0);
    EXPECT_EQ(result.report.source_node_count, 11u);
    EXPECT_EQ(result.report.node_count, graph.at("nodes").size());
    EXPECT_EQ(result.report.link_count, graph.at("links").size());
}

TEST(Material_maker_import, renamed_parameters_and_port_remaps)
{
    const Material_maker_import_result result = import_fixture("basic.ptex");
    const nlohmann::json& graph = result.texture_graph;
    const int blend = find_node(graph, "blend", 0, -50);
    ASSERT_GE(blend, 0);
    const nlohmann::json& parameters = parameters_of(graph, blend);
    EXPECT_EQ(parameters.at("amount1"), 0.75);
    EXPECT_EQ(parameters.at("blend_type1"), 2);
    EXPECT_FALSE(parameters.contains("amount"));
    // blend.mmg s1 (layer), s2 (base) -> blend2 b (base, 0), l1 (layer, 1).
    EXPECT_TRUE(has_link(graph, find_node(graph, "colorize", -200, -100), 0, blend, 1));
    EXPECT_TRUE(has_link(graph, find_node(graph, "uniform", -200, 0), 0, blend, 0));

    // normal_map.mmg onto the library group normal_map: param0 -> size, param1 -> strength, param2 dropped, param4 -> buffer.
    const int normal_map = find_node(graph, "normal_map", 200, 200);
    ASSERT_GE(normal_map, 0);
    const nlohmann::json& group_parameters = parameters_of(graph, normal_map);
    EXPECT_EQ(group_parameters.at("size"), 10);
    EXPECT_EQ(group_parameters.at("strength"), 1.5);
    EXPECT_EQ(group_parameters.at("buffer"), 1);
    EXPECT_EQ(group_parameters.at("param2"), 0); // the added value, not the dropped old format
    EXPECT_TRUE(has_note(result.report, "normal_map", "'param2' has no counterpart"));
    EXPECT_TRUE(has_link(graph, find_node(graph, "bricks", 0, 200), 0, normal_map, 0));
}

TEST(Material_maker_import, value_maps)
{
    const Material_maker_import_result result = import_fixture("basic.ptex");
    const nlohmann::json& graph = result.texture_graph;
    // translate_x "$time*0.1" stays GLSL: the node is of an embedded descriptor of transform's model (G9).
    int transform = -1;
    for (std::size_t i = 0; i < graph.at("nodes").size(); ++i) {
        const nlohmann::json& node = graph.at("nodes").at(i);
        if ((node.at("x") == (material_maker_position_scale * 200.0)) && (node.at("y") == (material_maker_position_scale * -50.0))) {
            transform = static_cast<int>(i);
        }
    }
    ASSERT_GE(transform, 0);
    EXPECT_TRUE(graph.at("nodes").at(static_cast<std::size_t>(transform)).at("type").get<std::string>().starts_with("mm_expr_"));
    const nlohmann::json& parameters = parameters_of(graph, transform);
    EXPECT_EQ(parameters.at("mode"), 1); // repeat true -> Repeat
    EXPECT_EQ(parameters.at("rotate"), 45.0);
    EXPECT_FALSE(parameters.contains("translate_x")); // the formula took its place in the GLSL
    EXPECT_FALSE(has_dropped(result.report, "transform", "translate_x", "expression"));
    EXPECT_TRUE(has_note(result.report, "transform", "'unknown_key' is not a parameter"));

    const int bricks = find_node(graph, "bricks", 0, 200);
    ASSERT_GE(bricks, 0);
    EXPECT_EQ(parameters_of(graph, bricks).at("pattern"), 3); // bricks3 inserts Flemish Bond at index 2

    const Material_maker_import_result unmapped = import_json(R"({"nodes": [
        {"name": "b", "type": "bricks", "parameters": {"pattern": 7}}
    ], "connections": []})");
    const int unmapped_bricks = find_node(unmapped.texture_graph, "bricks", 0, 0);
    ASSERT_GE(unmapped_bricks, 0);
    EXPECT_FALSE(parameters_of(unmapped.texture_graph, unmapped_bricks).contains("pattern"));
    EXPECT_TRUE(has_dropped(unmapped.report, "b", "pattern", "has no counterpart"));
}

TEST(Material_maker_import, added_values)
{
    const Material_maker_import_result result = import_fixture("basic.ptex");
    const nlohmann::json& graph = result.texture_graph;
    const int fbm = find_node(graph, "fbm", 0, 100);
    ASSERT_GE(fbm, 0);
    const nlohmann::json& parameters = parameters_of(graph, fbm);
    EXPECT_EQ(parameters.at("lacunarity"), 2.0);
    EXPECT_EQ(parameters.at("noise"), 11); // fbm4 inserts Cellular 7, 8
    EXPECT_EQ(parameters.at("iterations"), 5.0);
    EXPECT_EQ(parameters.at("seed"), 0.25);
    EXPECT_FALSE(is_approximate(result.report, "fbm3"));
}

TEST(Material_maker_import, float_value_map_and_one_to_many_parameters)
{
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "w", "type": "warp_dilation", "parameters": {"mode": 1, "d": 0.25}},
        {"name": "s", "type": "warp_dilation", "parameters": {"mode": 2}},
        {"name": "u", "type": "weave", "parameters": {"width": 0.6, "columns": 3}}
    ], "connections": []})");
    const nlohmann::json& graph = result.texture_graph;
    const int cw = find_node(graph, "warp_dilation3", 0, 0);
    ASSERT_GE(cw, 0);
    EXPECT_EQ(parameters_of(graph, cw).at("angle"), -90.0); // Contour (ccw)
    EXPECT_EQ(parameters_of(graph, cw).at("d"), 0.25);
    EXPECT_FALSE(parameters_of(graph, cw).contains("mode"));
    EXPECT_TRUE(is_approximate(result.report, "w"));
    const nlohmann::json& warps = graph.at("nodes");
    int slope = -1;
    for (std::size_t i = 0; i < warps.size(); ++i) {
        if ((warps[i].at("type") == "warp_dilation3") && (static_cast<int>(i) != cw)) {
            slope = static_cast<int>(i);
        }
    }
    ASSERT_GE(slope, 0);
    EXPECT_EQ(parameters_of(graph, slope).at("angle"), 0.0); // Slope

    const int weave = find_node(graph, "weave", 0, 0);
    ASSERT_GE(weave, 0);
    EXPECT_EQ(parameters_of(graph, weave).at("width_x").get<float>(), 0.6f);
    EXPECT_EQ(parameters_of(graph, weave).at("width_y").get<float>(), 0.6f);
    EXPECT_EQ(parameters_of(graph, weave).at("columns"), 3.0);
    EXPECT_EQ(parameters_of(graph, weave).at("stitch"), 1.0);
    EXPECT_FALSE(parameters_of(graph, weave).contains("width"));

    const Material_maker_import_result unmapped = import_json(R"({"nodes": [
        {"name": "w", "type": "warp_dilation", "parameters": {"mode": 5}}
    ], "connections": []})");
    EXPECT_TRUE(has_dropped(unmapped.report, "w", "mode", "has no counterpart"));
}

TEST(Material_maker_import, inserted_output_node)
{
    const Material_maker_import_result result = import_fixture("basic.ptex");
    const nlohmann::json& graph = result.texture_graph;
    const int bricks   = find_node(graph, "bricks", 0, 200);
    const int inserted = find_node(graph, "fill_to_random_color3", 0, 280);
    const int material = find_node(graph, "material_output", 400, 0);
    ASSERT_GE(bricks, 0);
    ASSERT_GE(inserted, 0);
    ASSERT_GE(material, 0);
    EXPECT_TRUE(has_link(graph, bricks, 1, inserted, 0));
    EXPECT_TRUE(has_link(graph, inserted, 0, material, 10)); // the old random color into emission
    EXPECT_TRUE(parameters_of(graph, inserted).contains("seed"));

    // bricks.mmg output 5 (corner uv) has no counterpart on bricks3.
    const Material_maker_left_out_link* link = find_link(result.report, "bricks", "Material");
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->from_port, 5);
    EXPECT_EQ(link->reason, Material_maker_link_reason::old_output);
}

TEST(Material_maker_import, inserted_output_node_parameters)
{
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "b", "type": "bricks", "parameters": {}, "node_position": {"x": 0, "y": 0}},
        {"name": "u", "type": "custom_uv", "parameters": {}, "node_position": {"x": 200, "y": 0}},
        {"name": "p", "type": "math", "parameters": {}, "node_position": {"x": 200, "y": 100}}
    ], "connections": [
        {"from": "b", "from_port": 4, "to": "u", "to_port": 1},
        {"from": "b", "from_port": 3, "to": "p", "to_port": 0}
    ]})");
    const nlohmann::json& graph = result.texture_graph;
    const int bricks   = find_node(graph, "bricks", 0, 0);
    const int uv       = find_node(graph, "fill_to_uv2", 0, 80);
    const int position = find_node(graph, "fill_to_position2", 0, 80);
    ASSERT_GE(bricks, 0);
    ASSERT_GE(uv, 0);
    ASSERT_GE(position, 0);
    EXPECT_TRUE(has_link(graph, bricks, 1, uv, 0));
    EXPECT_TRUE(has_link(graph, bricks, 1, position, 0));
    EXPECT_EQ(parameters_of(graph, uv).at("mode"), 1);       // Square: oldbrick_uv
    EXPECT_EQ(parameters_of(graph, position).at("axis"), 1); // Y
    EXPECT_TRUE(result.report.left_out_links.empty());
    EXPECT_EQ(count_type(graph, "fill_to_random_color3"), 0); // output 1 is read by no link
    EXPECT_EQ(count_type(graph, "fill_to_position2"), 1);
}

TEST(Material_maker_import, approximate_rows_in_report)
{
    const Material_maker_import_result basic = import_fixture("basic.ptex");
    EXPECT_TRUE(is_approximate(basic.report, "bricks"));
    EXPECT_TRUE(is_approximate(basic.report, "normal_map"));
    EXPECT_FALSE(is_approximate(basic.report, "blend"));

    const Material_maker_import_result left_out = import_fixture("left_out.ptex");
    EXPECT_TRUE(is_approximate(left_out.report, "fbm2"));
    EXPECT_TRUE(is_approximate(left_out.report, "voronoi_old"));
    for (const Material_maker_approximate_node& node : left_out.report.approximate) {
        EXPECT_FALSE(node.reason.empty()) << node.name;
    }
}

TEST(Material_maker_import, material_output)
{
    const Material_maker_import_result result = import_fixture("basic.ptex");
    const nlohmann::json& graph = result.texture_graph;
    const int material = find_node(graph, "material_output", 400, 0);
    ASSERT_GE(material, 0);
    EXPECT_EQ(count_type(graph, "material_output"), 1);
    const nlohmann::json& parameters = parameters_of(graph, material);
    EXPECT_EQ(parameters.at("size"), 1024);
    EXPECT_EQ(parameters.at("name"), "Imported");
    const int transform = source_of(graph, material, 1); // albedo (rgb pin): transform, of an mm_expr descriptor (G9)
    ASSERT_GE(transform, 0);
    EXPECT_EQ(graph.at("nodes").at(static_cast<std::size_t>(transform)).at("x"), material_maker_position_scale * 200.0);
    EXPECT_TRUE(graph.at("nodes").at(static_cast<std::size_t>(transform)).at("type").get<std::string>().starts_with("mm_expr_"));
    EXPECT_EQ(source_of(graph, material, 4), find_node(graph, "fbm", 0, 100));         // roughness
    EXPECT_EQ(source_of(graph, material, 6), find_node(graph, "normal_map", 200, 200)); // normal
    EXPECT_TRUE(has_note(result.report, "Material", "sss"));
    EXPECT_TRUE(has_note(result.report, "Material", "albedo_color"));
    EXPECT_TRUE(has_note(result.report, "Material", "metallic"));
    EXPECT_FALSE(has_note(result.report, "Material", "roughness 1"));

    const Material_maker_import_result left_out = import_fixture("left_out.ptex");
    const int unlit = find_node(left_out.texture_graph, "material_output", 400, 300);
    ASSERT_GE(unlit, 0);
    EXPECT_TRUE(has_note(left_out.report, "Unlit", "base color"));
    EXPECT_TRUE(has_note(left_out.report, "Unlit", "blend mode"));
    const int random_color = source_of(left_out.texture_graph, unlit, 0);
    ASSERT_GE(random_color, 0);
    EXPECT_EQ(left_out.texture_graph.at("nodes")[random_color].at("type"), "fill_to_random_color3");

    const Material_maker_import_result none = import_json(R"({"nodes": [{"name": "p", "type": "perlin", "parameters": {}}]})");
    EXPECT_EQ(count_type(none.texture_graph, "material_output"), 0);
    EXPECT_TRUE(has_note(none.report, "", "no material node"));
}

TEST(Material_maker_import, material_name_binds_the_first_material_node)
{
    Material_maker_import_options with_material = options();
    with_material.material_name = "Imported Material";
    const std::string basic_text = read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / "basic.ptex");
    const Material_maker_import_result basic = import_material_maker_graph_text(basic_text, with_material);
    const nlohmann::json& material_parameters = parameters_of(basic.texture_graph, find_node(basic.texture_graph, "material_output", 400, 0));
    EXPECT_EQ(material_parameters.at("material"), "Imported Material");
    EXPECT_EQ(material_parameters.at("assign"), true);

    const std::string left_out_text = read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / "left_out.ptex");
    const Material_maker_import_result left_out = import_material_maker_graph_text(left_out_text, with_material);
    EXPECT_EQ(parameters_of(left_out.texture_graph, find_node(left_out.texture_graph, "material_output", 400, 0)).at("material"), "Imported Material");
    EXPECT_FALSE(parameters_of(left_out.texture_graph, find_node(left_out.texture_graph, "material_output", 400, 300)).contains("material"));
    EXPECT_TRUE(has_note(left_out.report, "Unlit", "first material node drives it"));

    const Material_maker_import_result without = import_fixture("basic.ptex");
    EXPECT_FALSE(parameters_of(without.texture_graph, find_node(without.texture_graph, "material_output", 400, 0)).contains("material"));
}

TEST(Material_maker_import, rgba_fill_converter_insertion)
{
    const Material_maker_import_result result = import_fixture("conversions.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    expect_loadable(graph, "conversions");

    // uniform (rgba) -> old fill_to_uv, now fill_to_uv2 with a fill input.
    const int uniform    = find_node(graph, "uniform", 0, 0);
    const int fill_to_uv = find_node(graph, "fill_to_uv2", 200, 0);
    ASSERT_GE(uniform, 0);
    ASSERT_GE(fill_to_uv, 0);
    EXPECT_EQ(parameters_of(graph, fill_to_uv).at("mode"), 1);
    const int to_fill = source_of(graph, fill_to_uv, 0);
    ASSERT_GE(to_fill, 0);
    EXPECT_EQ(graph.at("nodes")[to_fill].at("type"), "rgba_to_fill");
    EXPECT_TRUE(has_link(graph, uniform, 0, to_fill, 0));

    // voronoi2 fill output -> blend2 rgba input.
    const int voronoi = find_node(graph, "voronoi", 0, 100);
    const int blend   = find_node(graph, "blend", 200, 100);
    ASSERT_GE(voronoi, 0);
    ASSERT_GE(blend, 0);
    const int to_rgba = source_of(graph, blend, 0);
    ASSERT_GE(to_rgba, 0);
    EXPECT_EQ(graph.at("nodes")[to_rgba].at("type"), "fill_to_rgba");
    EXPECT_TRUE(has_link(graph, voronoi, 2, to_rgba, 0));

    // sdf2d has no conversion into f.
    const Material_maker_left_out_link* link = find_link(result.report, "sdcircle", "colorize3");
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->reason, Material_maker_link_reason::incompatible);
}

TEST(Material_maker_import, buffer)
{
    const Material_maker_import_result result = import_fixture("conversions.ptex");
    const nlohmann::json& graph = result.texture_graph;
    const int perlin   = find_node(graph, "perlin", 0, 200);
    const int buffer   = find_node(graph, "buffer", 200, 200);
    const int colorize = find_node(graph, "colorize", 400, 200);
    ASSERT_GE(buffer, 0);
    EXPECT_TRUE(has_link(graph, perlin, 0, buffer, 0)); // f producer -> f pin
    EXPECT_TRUE(has_link(graph, buffer, 2, colorize, 0)); // Material Maker's buffer is rgba
    const nlohmann::json& parameters = parameters_of(graph, buffer);
    EXPECT_EQ(parameters.at("size"), 2048);
    EXPECT_EQ(parameters.at("format"), "float32");
    EXPECT_EQ(parameters.at("filter"), "nearest");
    EXPECT_EQ(parameters.at("mipmap"), false);
    EXPECT_EQ(parameters.at("pause"), false);
    EXPECT_TRUE(has_note(result.report, "buffer", "4096"));

    const int big_buffer = find_node(graph, "buffer", 200, 300);
    ASSERT_GE(big_buffer, 0);
    const nlohmann::json& big_parameters = parameters_of(graph, big_buffer);
    EXPECT_EQ(big_parameters.at("size"), 1024);
    EXPECT_EQ(big_parameters.at("format"), "float16");
    EXPECT_EQ(big_parameters.at("filter"), "linear");
    EXPECT_EQ(big_parameters.at("mipmap"), true); // version 2
    const int to_rgba = source_of(graph, big_buffer, 2); // a fill goes to the rgba pin through fill_to_rgba
    ASSERT_GE(to_rgba, 0);
    EXPECT_EQ(graph.at("nodes")[to_rgba].at("type"), "fill_to_rgba");
}

TEST(Material_maker_import, reroute)
{
    const Material_maker_import_result result = import_fixture("conversions.ptex");
    const nlohmann::json& graph = result.texture_graph;
    const int perlin    = find_node(graph, "perlin", 0, 200);
    const int reroute   = find_node(graph, "reroute", 200, 400);
    const int colorize2 = find_node(graph, "colorize", 400, 400);
    ASSERT_GE(reroute, 0);
    EXPECT_TRUE(has_link(graph, perlin, 0, reroute, 0));
    EXPECT_TRUE(has_link(graph, reroute, 0, colorize2, 0));

    // A fill through two reroutes: erhe's reroute is rgba, so the reroutes become a direct link.
    EXPECT_EQ(find_node(graph, "reroute", 200, 500), -1);
    EXPECT_EQ(find_node(graph, "reroute", 300, 500), -1);
    EXPECT_EQ(count_type(graph, "reroute"), 1);
    const int fill_to_uv2 = find_node(graph, "fill_to_uv2", 400, 500);
    ASSERT_GE(fill_to_uv2, 0);
    EXPECT_TRUE(has_link(graph, find_node(graph, "voronoi", 0, 100), 2, fill_to_uv2, 0));
    EXPECT_EQ(find_link(result.report, "reroute_fill2", "fill_to_uv2"), nullptr);
}

TEST(Material_maker_import, generic_size_is_the_arity)
{
    // blend2 at 3 layers: pins b, l1, a1, l2, a2, l3, a3; its generic parameters keep Material Maker's names.
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "bg", "type": "uniform", "node_position": {"x": 0, "y": 0}},
        {"name": "top", "type": "uniform", "node_position": {"x": 0, "y": 100}},
        {"name": "mask", "type": "uniform", "node_position": {"x": 0, "y": 200}},
        {"name": "mix", "type": "blend2", "generic_size": 3, "node_position": {"x": 100, "y": 0},
         "parameters": {"amount1": 0.25, "amount3": 0.75, "blend_type3": 2}},
        {"name": "wide", "type": "blend2", "generic_size": 9, "node_position": {"x": 100, "y": 300}}
    ], "connections": [
        {"from": "bg", "from_port": 0, "to": "mix", "to_port": 0},
        {"from": "top", "from_port": 0, "to": "mix", "to_port": 5},
        {"from": "mask", "from_port": 0, "to": "mix", "to_port": 6}
    ]})");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    const int mix = find_node(graph, "blend", 100, 0);
    ASSERT_GE(mix, 0);
    EXPECT_EQ(parameters_of(graph, mix).at("arity"), 3);
    EXPECT_EQ(parameters_of(graph, mix).at("amount1"), 0.25);
    EXPECT_EQ(parameters_of(graph, mix).at("amount3"), 0.75);
    EXPECT_EQ(parameters_of(graph, mix).at("blend_type3"), 2);
    EXPECT_TRUE(has_link(graph, find_node(graph, "uniform", 0, 0),   0, mix, 0));
    EXPECT_TRUE(has_link(graph, find_node(graph, "uniform", 0, 100), 0, mix, 5));
    EXPECT_TRUE(has_link(graph, find_node(graph, "uniform", 0, 200), 0, mix, 6));
    const Material_maker_left_out_node* wide = find_left_out(result.report, "wide");
    ASSERT_NE(wide, nullptr);
    EXPECT_EQ(wide->reason, Material_maker_left_out_reason::generic_arity);
    EXPECT_EQ(find_node(graph, "blend", 100, 300), -1);
}

TEST(Material_maker_import, links_into_the_ports_of_a_grown_node_stay_in_range)
{
    // mwf_mix repeats five inputs (h, c, orm, em, nm) per layer: at arity 2 the second layer's h is port 5 and port 10 is past the last.
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "g", "type": "uniform_greyscale", "node_position": {"x": 0, "y": 0}},
        {"name": "mix", "type": "mwf_mix", "generic_size": 2, "node_position": {"x": 100, "y": 0}}
    ], "connections": [
        {"from": "g", "from_port": 0, "to": "mix", "to_port": 5},
        {"from": "g", "from_port": 0, "to": "mix", "to_port": 10}
    ]})");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "grown mwf_mix");
    const nlohmann::json& graph = result.texture_graph;
    const int mix = find_node(graph, "mwf_mix", 100, 0);
    ASSERT_GE(mix, 0);
    EXPECT_EQ(parameters_of(graph, mix).at("arity"), 2);
    EXPECT_TRUE(has_link(graph, find_node(graph, "uniform_greyscale", 0, 0), 0, mix, 5));
    EXPECT_EQ(graph.at("links").size(), 1u);
    const Material_maker_left_out_link* past = find_link(result.report, "g", "mix");
    ASSERT_NE(past, nullptr);
    EXPECT_EQ(past->to_port, 10);
    EXPECT_EQ(past->reason, Material_maker_link_reason::dangling);
}

TEST(Material_maker_import, generic_size_on_a_node_without_generic_ports)
{
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "c", "type": "colorize", "generic_size": 2}
    ]})");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const Material_maker_left_out_node* node = find_left_out(result.report, "c");
    ASSERT_NE(node, nullptr);
    EXPECT_EQ(node->reason, Material_maker_left_out_reason::unported);
}

TEST(Material_maker_import, inline_shader_generic_size_is_the_arity)
{
    const std::string shader = R"json({"name": "Inline", "global": "", "code": "vec4 $(name_uv)_s = vec4(0.0);\n#for\n$(name_uv)_s += $in#($uv);\n#end\n",
        "instance": "", "inputs": [{"name": "in#", "type": "rgba", "default": "vec4(0.0)"}],
        "outputs": [{"rgba": "$(name_uv)_s", "type": "rgba"}], "parameters": []})json";
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "a", "type": "uniform", "node_position": {"x": 0, "y": 0}},
        {"name": "b", "type": "uniform", "node_position": {"x": 0, "y": 100}},
        {"name": "sum", "type": "shader", "generic_size": 2, "node_position": {"x": 100, "y": 0}, "parameters": {}, "shader_model": )" + shader + R"(},
        {"name": "huge", "type": "shader", "generic_size": 17, "node_position": {"x": 100, "y": 100}, "parameters": {}, "shader_model": )" + shader + R"(}
    ], "connections": [
        {"from": "a", "from_port": 0, "to": "sum", "to_port": 0},
        {"from": "b", "from_port": 0, "to": "sum", "to_port": 1}
    ]})");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    ASSERT_EQ(result.texture_graph.at("descriptors").size(), 1u);
    const std::string name = result.texture_graph.at("descriptors")[0].at("name").get<std::string>();
    const int sum = find_node(graph, name, 100, 0);
    ASSERT_GE(sum, 0);
    EXPECT_EQ(parameters_of(graph, sum).at("arity"), 2);
    EXPECT_TRUE(has_link(graph, find_node(graph, "uniform", 0, 0),   0, sum, 0));
    EXPECT_TRUE(has_link(graph, find_node(graph, "uniform", 0, 100), 0, sum, 1));
    const Material_maker_left_out_node* huge = find_left_out(result.report, "huge");
    ASSERT_NE(huge, nullptr);
    EXPECT_EQ(huge->reason, Material_maker_left_out_reason::generic_arity);
}

TEST(Material_maker_import, inline_shader_nodes)
{
    const Material_maker_import_result result = import_fixture("inline.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "inline");
    EXPECT_TRUE(result.report.left_out.empty());
    // Two nodes with one shader model share one descriptor, named by a hash of its source.
    ASSERT_TRUE(result.texture_graph.contains("descriptors"));
    ASSERT_EQ(result.texture_graph.at("descriptors").size(), 1u);
    const std::string inline_name = result.texture_graph.at("descriptors")[0].at("name").get<std::string>();
    ASSERT_EQ(inline_name.size(), std::string_view{"mm_inline_"}.size() + 16u) << inline_name;
    EXPECT_EQ(inline_name.rfind("mm_inline_", 0), 0u) << inline_name;
    EXPECT_EQ(inline_name.find_first_not_of("0123456789abcdef", std::string_view{"mm_inline_"}.size()), std::string::npos) << inline_name;
    EXPECT_EQ(count_type(result.texture_graph, inline_name), 2);

    // The name follows the source, not the node or the file: the same model in another graph gets the same name.
    nlohmann::json renamed = nlohmann::json::parse(read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / "inline.ptex"));
    for (nlohmann::json& node : renamed.at("nodes")) {
        if (node.value("name", std::string{}) == "inline_a") {
            node["name"] = "shader_1";
        }
    }
    const Material_maker_import_result other_file = import_json(renamed.dump());
    ASSERT_TRUE(other_file.error.empty()) << other_file.error;
    ASSERT_EQ(other_file.texture_graph.at("descriptors").size(), 1u);
    EXPECT_EQ(other_file.texture_graph.at("descriptors")[0].at("name"), inline_name);
    for (nlohmann::json& node : renamed.at("nodes")) {
        if (node.value("name", std::string{}) == "shader_1") {
            node["shader_model"]["code"] = "float $(name_uv)_changed = 0.0;";
        }
    }
    const Material_maker_import_result other_model = import_json(renamed.dump());
    ASSERT_TRUE(other_model.error.empty()) << other_model.error;
    ASSERT_EQ(other_model.texture_graph.at("descriptors").size(), 2u);
    EXPECT_NE(other_model.texture_graph.at("descriptors")[0].at("name"), other_model.texture_graph.at("descriptors")[1].at("name"));

    const int inline_node = find_node(result.texture_graph, inline_name, 0, 0);
    ASSERT_GE(inline_node, 0);
    EXPECT_EQ(parameters_of(result.texture_graph, inline_node).at("gain"), 0.75);
    const int material = find_node(result.texture_graph, "material_output", 400, 0);
    ASSERT_GE(material, 0);
    EXPECT_EQ(source_of(result.texture_graph, material, 1), inline_node); // albedo, the rgba slot of its pair

    // A model the limits refuse is left out with the refusal, and its consumer reads the default.
    const Material_maker_import_result refused = import_fixture("left_out.ptex");
    const Material_maker_left_out_node* node = find_left_out(refused.report, "inline_shader");
    ASSERT_NE(node, nullptr);
    EXPECT_EQ(node->reason, Material_maker_left_out_reason::inline_shader);
    EXPECT_NE(node->detail.find("no_such_include"), std::string::npos) << node->detail;
}

TEST(Material_maker_import, node_count_limit)
{
    nlohmann::json ptex = nlohmann::json{{"nodes", nlohmann::json::array()}, {"connections", nlohmann::json::array()}};
    for (int i = 0; i <= 20000; ++i) {
        ptex["nodes"].push_back(nlohmann::json{{"name", fmt::format("n{}", i)}, {"type", "uniform"}, {"parameters", nlohmann::json::object()}});
    }
    const Material_maker_import_result result = import_material_maker_graph(ptex, options());
    EXPECT_FALSE(result.error.empty());
    EXPECT_NE(result.error.find("20000"), std::string::npos) << result.error;
}

TEST(Material_maker_import, dropped_and_left_out_nodes)
{
    const Material_maker_import_result result = import_fixture("left_out.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "left_out");
    const Material_maker_import_report& report = result.report;
    EXPECT_FALSE(report.is_complete());

    class Expected
    {
    public:
        const char*                    name;
        Material_maker_left_out_reason reason;
        std::vector<std::string>       lost_inputs;
    };
    const Expected expected[] = {
        {"website_node",  Material_maker_left_out_reason::website,       {"colorize:0"}},
        {"sdf",           Material_maker_left_out_reason::three_d,       {}},
        {"raymarching",   Material_maker_left_out_reason::three_d,       {"colorize2:0"}},
        {"inline_shader", Material_maker_left_out_reason::inline_shader, {"Material:0"}},
        {"image",         Material_maker_left_out_reason::engine,        {"Material:3"}},
        {"unknown",       Material_maker_left_out_reason::unported,      {"Material:1"}},
        {"mix",           Material_maker_left_out_reason::generic_arity, {}},
    };
    EXPECT_EQ(report.left_out.size(), std::size(expected));
    for (const Expected& entry : expected) {
        const Material_maker_left_out_node* node = find_left_out(report, entry.name);
        ASSERT_NE(node, nullptr) << entry.name;
        EXPECT_EQ(node->reason, entry.reason) << entry.name;
        EXPECT_EQ(node->lost_inputs, entry.lost_inputs) << entry.name;
        EXPECT_FALSE(node->detail.empty()) << entry.name;
    }
    // The consumers stay, with the input unlinked.
    const int colorize = find_node(result.texture_graph, "colorize", 200, 0);
    ASSERT_GE(colorize, 0);
    EXPECT_EQ(source_of(result.texture_graph, colorize, 0), -1);
    // An empty inline graph is flattened: its output is unlinked, so the normal input reads its default.
    EXPECT_EQ(source_of(result.texture_graph, find_node(result.texture_graph, "material_output", 400, 0), 6), -1);
    // fbm2 lost its consumer: a node left out loses its own inputs without an entry.
    EXPECT_EQ(find_link(report, "fbm2", "mix"), nullptr);

    const nlohmann::json report_json = report.to_json();
    EXPECT_EQ(report_json.at("complete"), false);
    EXPECT_EQ(report_json.at("left_out").size(), std::size(expected));
    bool found_3d = false;
    for (const nlohmann::json& node : report_json.at("left_out")) {
        found_3d = found_3d || (node.at("reason") == "3d");
    }
    EXPECT_TRUE(found_3d);
    EXPECT_FALSE(report_json.at("approximate").empty());
}

TEST(Material_maker_import, malformed_files_are_refused)
{
    EXPECT_FALSE(import_json("not json").error.empty());
    EXPECT_FALSE(import_json("[1, 2]").error.empty());
    EXPECT_FALSE(import_json("{}").error.empty());
    EXPECT_FALSE(import_json(R"({"nodes": {}})").error.empty());
    EXPECT_FALSE(import_json(R"({"nodes": [], "connections": 3})").error.empty());
    const Material_maker_import_result empty = import_json(R"({"nodes": []})");
    EXPECT_TRUE(empty.error.empty());
    EXPECT_EQ(empty.texture_graph.at("nodes").size(), 0u);
}

TEST(Material_maker_import, malformed_nodes_and_connections)
{
    const Material_maker_import_result result = import_json(R"({
        "nodes": [
            5,
            {"type": "perlin"},
            {"name": "a", "type": "perlin", "parameters": [1, 2], "node_position": "here"},
            {"name": "a", "type": "uniform"},
            {"name": "no_type"},
            {"name": "c", "type": 7},
            {"name": "x", "type": "colorize", "parameters": {"gradient": 3}},
            {"name": "y", "type": "colorize", "parameters": {"gradient": {"points": "none", "interpolation": "x"}}},
            {"name": "z", "type": "uniform", "parameters": {"color": "red"}},
            {"name": "w", "type": "colorize"},
            {"name": "m", "type": "material", "parameters": {"size": "big"}}
        ],
        "connections": [
            {"from": "a", "from_port": -1, "to": "x", "to_port": 0},
            {"from": "a", "from_port": 1.5, "to": "x", "to_port": 0},
            {"from": "a", "from_port": "0", "to": "x", "to_port": 0},
            {"from": 3, "from_port": 0, "to": "x", "to_port": 0},
            "connection",
            {"from": "nowhere", "from_port": 0, "to": "x", "to_port": 0},
            {"from": "a", "from_port": 0, "to": "nowhere", "to_port": 0},
            {"from": "a", "from_port": 5, "to": "w", "to_port": 0},
            {"from": "a", "from_port": 0, "to": "x", "to_port": 9},
            {"from": "a", "from_port": 0, "to": "m", "to_port": 99},
            {"from": "a", "from_port": 0, "to": "y", "to_port": 0},
            {"from": "a", "from_port": 0, "to": "y", "to_port": 0}
        ]
    })");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "malformed");
    const Material_maker_import_report& report = result.report;

    std::size_t malformed_nodes = 0;
    for (const Material_maker_left_out_node& node : report.left_out) {
        malformed_nodes += (node.reason == Material_maker_left_out_reason::malformed) ? 1 : 0;
    }
    EXPECT_EQ(malformed_nodes, 5u); // 5, no name, the second 'a', no type, type 7

    std::map<Material_maker_link_reason, int> link_reasons;
    for (const Material_maker_left_out_link& link : report.left_out_links) {
        ++link_reasons[link.reason];
    }
    EXPECT_EQ(link_reasons[Material_maker_link_reason::malformed], 5);
    EXPECT_EQ(link_reasons[Material_maker_link_reason::dangling], 5);
    EXPECT_EQ(link_reasons[Material_maker_link_reason::duplicate], 0); // the repeat of a -> y is no loss

    EXPECT_TRUE(has_dropped(report, "a", "parameters", "is not an object"));
    EXPECT_TRUE(has_dropped(report, "x", "gradient", "is not a gradient"));
    EXPECT_TRUE(has_dropped(report, "z", "color", "is not a color"));
    EXPECT_TRUE(has_note(report, "m", "size"));
    EXPECT_EQ(find_node(result.texture_graph, "perlin", 0, 0), 0);
}

TEST(Material_maker_import, cycles_are_broken)
{
    const Material_maker_import_result result = import_json(R"({
        "nodes": [
            {"name": "a", "type": "blend2", "node_position": {"x": 0, "y": 0}},
            {"name": "b", "type": "blend2", "node_position": {"x": 100, "y": 0}},
            {"name": "c", "type": "blend2", "node_position": {"x": 200, "y": 0}},
            {"name": "self", "type": "blend2", "node_position": {"x": 300, "y": 0}},
            {"name": "r1", "type": "reroute"},
            {"name": "r2", "type": "reroute"}
        ],
        "connections": [
            {"from": "a", "from_port": 0, "to": "b", "to_port": 0},
            {"from": "b", "from_port": 0, "to": "c", "to_port": 0},
            {"from": "c", "from_port": 0, "to": "a", "to_port": 0},
            {"from": "self", "from_port": 0, "to": "self", "to_port": 1},
            {"from": "r1", "from_port": 0, "to": "r2", "to_port": 0},
            {"from": "r2", "from_port": 0, "to": "r1", "to_port": 0}
        ]
    })");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "cycles");
    int cycles = 0;
    for (const Material_maker_left_out_link& link : result.report.left_out_links) {
        cycles += (link.reason == Material_maker_link_reason::cycle) ? 1 : 0;
    }
    EXPECT_EQ(cycles, 3); // c -> a, self -> self, r2 -> r1
    EXPECT_EQ(result.texture_graph.at("links").size(), 3u);
}

TEST(Material_maker_import, trailing_commas_and_strings)
{
    const Material_maker_import_result result = import_json(R"({
        "label": "a ,] b ,}",
        "nodes": [
            {"name": "u,]", "type": "uniform", "parameters": {"color": {"r": 1, "g": 0, "b": 0, "a": 1,},},},
        ],
    })");
    ASSERT_TRUE(result.error.empty()) << result.error;
    ASSERT_EQ(result.texture_graph.at("nodes").size(), 1u);
    EXPECT_EQ(parameters_of(result.texture_graph, 0).at("color"), nlohmann::json::array({1.0, 0.0, 0.0, 1.0}));
}

// Every example graph of a Material Maker checkout named by ERHE_MATERIAL_MAKER_DIR imports without an error into a loadable graph.
TEST(Material_maker_import, material_maker_examples)
{
    const char* root = std::getenv("ERHE_MATERIAL_MAKER_DIR");
    if (root == nullptr) {
        GTEST_SKIP() << "ERHE_MATERIAL_MAKER_DIR is not set";
    }
    const std::filesystem::path directory = std::filesystem::path{root} / "material_maker" / "examples";
    if (!std::filesystem::is_directory(directory)) {
        GTEST_SKIP() << directory.string() << " does not exist";
    }
    std::vector<std::filesystem::path> files;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{directory}) {
        if (entry.path().extension() == ".ptex") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    ASSERT_FALSE(files.empty());
    int complete = 0;
    for (const std::filesystem::path& path : files) {
        const Material_maker_import_result result = import_material_maker_graph_text(read_text(path), options());
        ASSERT_TRUE(result.error.empty()) << path.filename().string() << ": " << result.error;
        expect_loadable(result.texture_graph, path.filename().string());
        if (!result.geometry_graph.is_null()) {
            expect_geometry_loadable(result.geometry_graph, path.filename().string());
        }
        complete += result.report.is_complete() ? 1 : 0;
        std::string left_out;
        for (const Material_maker_left_out_node& node : result.report.left_out) {
            left_out += " " + node.mm_type + "(" + c_str(node.reason) + ")";
        }
        std::string dropped;
        for (const Material_maker_approximate_node& node : result.report.approximate) {
            if (!node.parameter.empty()) {
                dropped += " " + node.mm_type + "." + node.parameter;
            }
        }
        testing::Test::RecordProperty(
            path.stem().string(),
            fmt::format(
                "nodes {} -> {} + {} geometry, links {} -> {} + {} geometry, approximate {}, notes {}, left out:{}, dropped parameters:{}",
                result.report.source_node_count, result.report.node_count, result.report.geometry_node_count,
                result.report.source_link_count, result.report.link_count, result.report.geometry_link_count,
                result.report.approximate.size(), result.report.notes.size(), left_out, dropped
            )
        );
    }
    testing::Test::RecordProperty("complete", fmt::format("{} of {} examples import whole", complete, files.size()));
}

TEST(Material_maker_import, older_versions_of_ported_nodes)
{
    // seven_segment2.mmg and roman_numerals3.mmg insert number_map before bevel_map.
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "u", "type": "uniform_greyscale", "node_position": {"x": 0, "y": 0}},
        {"name": "s", "type": "seven_segment", "node_position": {"x": 100, "y": 0}},
        {"name": "r", "type": "roman_numerals", "node_position": {"x": 200, "y": 0}},
        {"name": "c", "type": "bezier_curve", "node_position": {"x": 300, "y": 0}}
    ], "connections": [
        {"from": "u", "from_port": 0, "to": "s", "to_port": 0},
        {"from": "u", "from_port": 0, "to": "r", "to_port": 0}
    ]})");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "older versions");
    const nlohmann::json& graph = result.texture_graph;
    const int uniform = find_node(graph, "uniform_greyscale", 0, 0);
    const int seven   = find_node(graph, "seven_segment", 100, 0);
    const int roman   = find_node(graph, "roman_numerals", 200, 0);
    ASSERT_GE(uniform, 0);
    ASSERT_GE(seven, 0);
    ASSERT_GE(roman, 0);
    EXPECT_TRUE(has_link(graph, uniform, 0, seven, 1)); // bevel_map
    EXPECT_TRUE(has_link(graph, uniform, 0, roman, 1));
    EXPECT_FALSE(is_approximate(result.report, "s"));
    EXPECT_TRUE(is_approximate(result.report, "r"));
    // erhe's bezier_curve is ported from curve.mmg: the same name alone maps nothing.
    const Material_maker_left_out_node* curve = find_left_out(result.report, "c");
    ASSERT_NE(curve, nullptr);
    EXPECT_EQ(curve->reason, Material_maker_left_out_reason::unported);
}

TEST(Material_maker_import, deep_json_is_refused)
{
    constexpr int levels = 100000;
    std::string brackets = R"({"nodes": [{"name": "u", "type": "uniform", "parameters": {"color": )";
    brackets.append(levels, '[');
    brackets.append(levels, ']');
    brackets += "}}]}";
    const Material_maker_import_result in_parameter = import_json(brackets);
    EXPECT_NE(in_parameter.error.find("deeper"), std::string::npos) << in_parameter.error;

    std::string graphs;
    for (int i = 0; i < levels; ++i) {
        graphs += R"({"name": "g", "type": "graph", "nodes": [)";
    }
    for (int i = 0; i < levels; ++i) {
        graphs += "]}";
    }
    const Material_maker_import_result nested = import_json(R"({"nodes": [)" + graphs + "]}");
    EXPECT_NE(nested.error.find("deeper"), std::string::npos) << nested.error;

    // The JSON entry point refuses a deep value too (built without the recursion a parse of text would avoid).
    nlohmann::json deep = nlohmann::json::array();
    for (int i = 0; i < 300; ++i) {
        deep = nlohmann::json::array({std::move(deep)});
    }
    const Material_maker_import_result value = import_material_maker_graph(nlohmann::json{{"nodes", nlohmann::json::array({deep})}}, options());
    EXPECT_NE(value.error.find("deeper"), std::string::npos) << value.error;
}

TEST(Material_maker_import, hostile_sizes_end_quickly)
{
    // Nodes of inline graphs count before flattening.
    nlohmann::json inner = nlohmann::json::array();
    for (int i = 0; i < 12000; ++i) {
        inner.push_back({{"name", fmt::format("n{}", i)}, {"type", "uniform"}});
    }
    const nlohmann::json two_graphs{{"nodes", {
        {{"name", "a"}, {"type", "graph"}, {"nodes", inner}},
        {{"name", "b"}, {"type", "graph"}, {"nodes", inner}}
    }}};
    EXPECT_NE(import_material_maker_graph(two_graphs, options()).error.find("more than"), std::string::npos);

    // A ring of reroutes, each read by a switch and a colorize, and a loop through group boundaries.
    constexpr int ring = 4000;
    nlohmann::json nodes = nlohmann::json::array();
    nlohmann::json connections = nlohmann::json::array();
    for (int i = 0; i < ring; ++i) {
        nodes.push_back({{"name", fmt::format("r{}", i)}, {"type", "reroute"}});
        nodes.push_back({{"name", fmt::format("s{}", i)}, {"type", "switch"}, {"parameters", {{"outputs", 1}, {"choices", 2}}}});
        nodes.push_back({{"name", fmt::format("c{}", i)}, {"type", "colorize"}});
        connections.push_back({{"from", fmt::format("r{}", (i + 1) % ring)}, {"from_port", 0}, {"to", fmt::format("r{}", i)}, {"to_port", 0}});
        connections.push_back({{"from", fmt::format("r{}", i)}, {"from_port", 0}, {"to", fmt::format("s{}", i)}, {"to_port", 0}});
        connections.push_back({{"from", fmt::format("r{}", i)}, {"from_port", 0}, {"to", fmt::format("c{}", i)}, {"to_port", 0}});
    }
    nlohmann::json loop_nodes = nlohmann::json::array({{{"name", "gen_inputs"}, {"type", "ios"}}, {{"name", "gen_outputs"}, {"type", "ios"}}});
    nlohmann::json loop_connections = nlohmann::json::array({{{"from", "gen_inputs"}, {"from_port", 0}, {"to", "gen_outputs"}, {"to_port", 0}}});
    nodes.push_back({{"name", "G"}, {"type", "graph"}, {"nodes", loop_nodes}, {"connections", loop_connections}});
    connections.push_back({{"from", "G"}, {"from_port", 0}, {"to", "G"}, {"to_port", 0}});
    for (int i = 0; i < ring; ++i) {
        nodes.push_back({{"name", fmt::format("g{}", i)}, {"type", "colorize"}});
        connections.push_back({{"from", "G"}, {"from_port", 0}, {"to", fmt::format("g{}", i)}, {"to_port", 0}});
    }
    const Material_maker_import_result result = import_material_maker_graph(nlohmann::json{{"nodes", nodes}, {"connections", connections}}, options());
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "hostile");
}

TEST(Material_maker_import, non_finite_numbers_and_utf8_cuts)
{
    // "nan" and "inf" parse through from_chars; nlohmann refuses 1e999 in the text.
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "p", "type": "perlin", "parameters": {"scale_x": "nan", "scale_y": "inf", "iterations": "-inf"}},
        {"name": "f", "type": "perlin", "parameters": {"scale_x": 1e300}},
        {"name": "b", "type": "buffer", "parameters": {"size": "inf"}},
        {"name": "i", "type": "iterate_buffer", "parameters": {"size": 1e300, "iterations": "1e300"}},
        {"name": "c", "type": "colorize", "parameters": {"gradient": {"interpolation": 1e300, "points": [{"pos": 1e300, "r": 1, "g": 0, "b": 0, "a": 1}]}}},
        {"name": "u", "type": "uniform", "parameters": {"color": "x\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4"}}
    ], "connections": [{"from": "x\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4\u00e4", "from_port": -1, "to": "u", "to_port": 0}]})");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "non-finite");
    EXPECT_TRUE(has_dropped(result.report, "p", "scale_x", "nan"));
    EXPECT_TRUE(has_dropped(result.report, "p", "scale_y", "inf"));
    EXPECT_TRUE(has_dropped(result.report, "f", "scale_x", "float range"));
    EXPECT_TRUE(has_dropped(result.report, "u", "color", "is not a color"));
    EXPECT_FALSE(result.report.is_complete());
    // The report's texts cut a multi-byte value on a code point boundary, so the report dumps as valid UTF-8.
    EXPECT_NO_THROW(static_cast<void>(result.report.to_json().dump()));
}

TEST(Material_maker_import, dropped_parameter_makes_the_import_partial)
{
    const Material_maker_import_result kept = import_json(R"({"nodes": [{"name": "p", "type": "perlin", "parameters": {"scale_x": 4}}]})");
    EXPECT_TRUE(kept.report.is_complete());
    const Material_maker_import_result dropped = import_json(R"json({"nodes": [{"name": "p", "type": "perlin", "parameters": {"scale_x": "length(1.0)"}}]})json");
    EXPECT_FALSE(dropped.report.is_complete());
    EXPECT_TRUE(has_dropped(dropped.report, "p", "scale_x", "expression"));
    EXPECT_EQ(dropped.report.to_json().at("approximate").at(0).at("parameter"), "scale_x");
}

TEST(Material_maker_import, stale_key_of_a_renamed_parameter)
{
    // normal_map.mmg's size is param0; a file may still carry a 'size' key, which Material Maker ignores.
    const Material_maker_import_result result = import_json(R"({"nodes": [
        {"name": "n", "type": "normal_map", "parameters": {"param0": 9, "size": 5}}
    ]})");
    ASSERT_TRUE(result.error.empty()) << result.error;
    ASSERT_EQ(result.texture_graph.at("nodes").size(), 1u);
    EXPECT_EQ(parameters_of(result.texture_graph, 0).at("size"), 9); // param0, not the stale size
    EXPECT_TRUE(has_note(result.report, "n", "'size' is not a parameter of Material Maker's normal_map"));
}

} // namespace editor
