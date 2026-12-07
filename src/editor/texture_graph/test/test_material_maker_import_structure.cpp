#include "material_maker_import_test_support.hpp"
#include "texture_graph/material_maker_import_structure.hpp"

#include <gtest/gtest.h>

#include <string>

namespace editor {

namespace {

auto flatten_fixture(const std::string& name, Material_maker_import_report& report) -> Material_maker_flat_graph
{
    const nlohmann::json root = nlohmann::json::parse(read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / name));
    return flatten_material_maker_graph(root, report);
}

auto find_flat(const Material_maker_flat_graph& graph, const std::string& name) -> const Material_maker_flat_node*
{
    for (const Material_maker_flat_node& node : graph.nodes) {
        if (node.name == name) {
            return &node;
        }
    }
    return nullptr;
}

auto has_connection(const Material_maker_flat_graph& graph, const std::string& from, const int from_port, const std::string& to, const int to_port) -> bool
{
    for (const Material_maker_connection& connection : graph.connections) {
        if ((connection.from == from) && (connection.from_port == from_port) && (connection.to == to) && (connection.to_port == to_port)) {
            return true;
        }
    }
    return false;
}

auto has_input(const Material_maker_flat_graph& graph, const std::string& to, const int to_port) -> bool
{
    for (const Material_maker_connection& connection : graph.connections) {
        if ((connection.to == to) && (connection.to_port == to_port)) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(Material_maker_import_structure, nested_groups_are_flattened)
{
    Material_maker_import_report report;
    const Material_maker_flat_graph graph = flatten_fixture("nested.ptex", report);

    // Inner names carry the path of their groups, so equal names on two levels stay apart.
    for (const char* name : {"perlin", "colorize", "Material", "G/colorize", "G/perlin", "G/perlin_locked", "G/blend", "G/H/colorize", "G/H/perlin", "G/H/blend"}) {
        EXPECT_NE(find_flat(graph, name), nullptr) << name;
    }
    EXPECT_EQ(graph.nodes.size(), 10u); // no graph, ios or remote node
    EXPECT_EQ(find_flat(graph, "G"), nullptr);
    EXPECT_EQ(find_flat(graph, "G/gen_inputs"), nullptr);

    EXPECT_TRUE(has_connection(graph, "perlin",      0, "G/colorize", 0)); // into a group through gen_inputs
    EXPECT_TRUE(has_connection(graph, "G/colorize",  0, "G/H/blend",  0)); // into a nested group
    EXPECT_TRUE(has_connection(graph, "G/H/perlin",  0, "G/H/blend",  1)); // compact connections
    EXPECT_TRUE(has_connection(graph, "G/H/blend",   0, "G/blend",    0)); // out of a nested group through gen_outputs
    EXPECT_TRUE(has_connection(graph, "G/perlin",    0, "G/blend",    2));
    EXPECT_TRUE(has_connection(graph, "G/blend",     0, "Material",   0)); // out of a group
    EXPECT_TRUE(has_connection(graph, "perlin",      0, "Material",   2)); // a group output that passes a group input through
    EXPECT_TRUE(has_connection(graph, "perlin",      0, "colorize",   0));
    EXPECT_FALSE(has_input(graph, "G/blend", 1));  // an unlinked group input leaves the inner input unlinked
    EXPECT_FALSE(has_input(graph, "Material", 3)); // an unlinked group output
    EXPECT_EQ(graph.connections.size(), 8u);
    EXPECT_TRUE(report.left_out_links.empty());
    EXPECT_EQ(report.source_node_count, 18u);
    EXPECT_EQ(report.source_link_count, 15u);

    // Positions are offset by the enclosing graph nodes'.
    const Material_maker_flat_node* inner = find_flat(graph, "G/H/blend");
    ASSERT_NE(inner, nullptr);
    EXPECT_EQ(inner->json.at("node_position").at("x"), 1110.0);
    EXPECT_EQ(inner->json.at("node_position").at("y"), 2360.0);
}

TEST(Material_maker_import_structure, seeds_add_the_enclosing_graphs)
{
    Material_maker_import_report report;
    const Material_maker_flat_graph graph = flatten_fixture("nested.ptex", report);
    // gen_base.gd get_seed(): its own seed plus its parent graph's unless locked; the root's seed is 0.125, G's 0.25, H is locked at 0.5.
    EXPECT_EQ(find_flat(graph, "perlin")->json.at("seed"),          0.625);
    EXPECT_EQ(find_flat(graph, "G/perlin")->json.at("seed"),        0.4375);
    EXPECT_EQ(find_flat(graph, "G/perlin_locked")->json.at("seed"), 0.375);
    EXPECT_EQ(find_flat(graph, "G/H/perlin")->json.at("seed"),      0.53125);

    const Material_maker_import_result result = import_flattened_fixture("nested.ptex");
    const int perlin = find_node(result.texture_graph, "perlin", 1110, 2340);
    ASSERT_GE(perlin, 0);
    EXPECT_EQ(parameters_of(result.texture_graph, perlin).at("seed"), 0.53125);
}

TEST(Material_maker_import_structure, named_parameters_through_levels)
{
    Material_maker_import_report report;
    const Material_maker_flat_graph graph = flatten_fixture("nested.ptex", report);
    // G's "$amount" is G's parameter "$outer", the root remote's 0.75 (the graph node's value wins over its remote's 0.1).
    EXPECT_EQ(find_flat(graph, "G/blend")->json.at("parameters").at("amount1"), 0.75);
    // H's "$hval" is H's parameter "$amount", then G's "$outer", then 0.75.
    EXPECT_EQ(find_flat(graph, "G/H/blend")->json.at("parameters").at("amount1"), 0.75);

    const Material_maker_import_result result = import_flattened_fixture("nested.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "nested");
    EXPECT_TRUE(result.report.is_complete());
    const int blend = find_node(result.texture_graph, "blend", 1200, 2000);
    ASSERT_GE(blend, 0);
    EXPECT_EQ(parameters_of(result.texture_graph, blend).at("amount1"), 0.75);
}

TEST(Material_maker_import_structure, portals)
{
    const Material_maker_import_result result = import_fixture("engine_nodes.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    const int perlin = find_node(graph, "perlin", 0, 0);
    EXPECT_EQ(source_of(graph, find_node(graph, "colorize", 400, 800), 0), perlin);
    EXPECT_EQ(source_of(graph, find_node(graph, "colorize", 400, 900), 0), -1); // no portal_in of the link
    EXPECT_EQ(count_type(graph, "portal"), 0);
}

TEST(Material_maker_import_structure, switch_per_output)
{
    const Material_maker_import_result result = import_fixture("engine_nodes.ptex");
    const nlohmann::json& graph = result.texture_graph;
    expect_loadable(graph, "engine_nodes");
    const int perlin   = find_node(graph, "perlin", 0, 0);
    const int uniform  = find_node(graph, "uniform", 0, 100);
    const int grey     = find_node(graph, "switch_grayscale", 200, 0);
    const int color    = find_node(graph, "switch", 200, 80);
    ASSERT_GE(grey, 0);
    ASSERT_GE(color, 0);
    EXPECT_EQ(parameters_of(graph, grey).at("source"), 1);
    EXPECT_EQ(parameters_of(graph, color).at("source"), 1);
    // Input c * outputs + o is choice c of output o.
    EXPECT_TRUE(has_link(graph, perlin,  0, grey,  0));
    EXPECT_TRUE(has_link(graph, perlin,  0, grey,  1));
    EXPECT_TRUE(has_link(graph, uniform, 0, color, 0));
    EXPECT_TRUE(has_link(graph, uniform, 0, color, 1));
    EXPECT_TRUE(has_link(graph, grey,  0, find_node(graph, "colorize", 400, 0), 0));
    EXPECT_TRUE(has_link(graph, color, 0, find_node(graph, "blend", 400, 100), 0));

    // A fill switch output has no erhe form; a switch of 5 choices is left out.
    EXPECT_TRUE(has_note(result.report, "switch_fill", "fill"));
    const Material_maker_left_out_link* into = find_link(result.report, "voronoi", "switch_fill");
    ASSERT_NE(into, nullptr);
    EXPECT_EQ(into->reason, Material_maker_link_reason::incompatible);
    const Material_maker_left_out_link* out = find_link(result.report, "switch_fill", "fill_to_uv");
    ASSERT_NE(out, nullptr);
    EXPECT_EQ(out->reason, Material_maker_link_reason::incompatible);
    const Material_maker_left_out_node* wide = find_left_out(result.report, "switch_wide");
    ASSERT_NE(wide, nullptr);
    EXPECT_EQ(wide->reason, Material_maker_left_out_reason::switch_arity);
}

TEST(Material_maker_import_structure, iterate_buffer_zone)
{
    const Material_maker_import_result result = import_fixture("engine_nodes.ptex");
    const nlohmann::json& graph = result.texture_graph;
    const int begin     = find_node(graph, "iterate_begin", 0, 600);
    const int end       = find_node(graph, "iterate_end", 0, 680);
    const int transform = find_node(graph, "transform", 200, 600);
    ASSERT_GE(begin, 0);
    ASSERT_GE(end, 0);
    EXPECT_EQ(parameters_of(graph, begin).at("zone"), 1);
    const nlohmann::json& parameters = parameters_of(graph, end);
    EXPECT_EQ(parameters.at("zone"), 1);
    EXPECT_EQ(parameters.at("size"), 2048);
    EXPECT_EQ(parameters.at("iterations"), 60);
    EXPECT_EQ(parameters.at("shrink"), true);
    EXPECT_EQ(parameters.at("format"), "float32");
    EXPECT_EQ(parameters.at("filter"), "nearest");
    EXPECT_EQ(parameters.at("mipmap"), false);
    EXPECT_TRUE(has_note(result.report, "iterate", "autostop"));
    EXPECT_TRUE(has_note(result.report, "iterate", "iterations 60"));
    EXPECT_TRUE(has_note(result.report, "iterate", "4096"));
    EXPECT_TRUE(has_link(graph, find_node(graph, "uniform", 0, 100), 0, end, 0)); // init
    EXPECT_TRUE(has_link(graph, begin, 0, transform, 0));                         // the previous iteration
    EXPECT_TRUE(has_link(graph, transform, 0, end, 1));                           // loop
    EXPECT_TRUE(has_link(graph, end, 0, find_node(graph, "material_output", 600, 0), 1));
}

TEST(Material_maker_import_structure, malformed_structure)
{
    const Material_maker_import_result result = import_flattened_json(R"({
        "nodes": [
            {"name": "u", "type": "uniform"},
            {"name": "bad_graph", "type": "graph", "nodes": 5},
            {"name": "G", "type": "graph", "nodes": [
                {"name": "gen_outputs", "type": "ios", "ports": [{"name": "o", "type": "rgba"}]},
                {"name": "loop", "type": "graph", "nodes": [
                    {"name": "gen_inputs", "type": "ios"}, {"name": "gen_outputs", "type": "ios"}
                ], "connections": [{"from": "gen_inputs", "from_port": 0, "to": "gen_outputs", "to_port": 0}]}
            ], "connections": [
                {"from": "loop", "from_port": 0, "to": "loop", "to_port": 0},
                {"from": "loop", "from_port": 0, "to": "gen_outputs", "to_port": 0},
                {"from": "nowhere", "from_port": 0, "to": "gen_outputs", "to_port": 1},
                "bad"
            ]},
            {"name": "c", "type": "colorize"},
            {"name": "c2", "type": "colorize"}
        ],
        "connections": {"c": {"0": {"node": "G", "port": 0}}, "c2": {"0": {"node": "G", "port": 1}, "x": 3}}
    })");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "malformed_structure");
    const Material_maker_left_out_node* bad = find_left_out(result.report, "bad_graph");
    ASSERT_NE(bad, nullptr);
    EXPECT_EQ(bad->reason, Material_maker_left_out_reason::malformed);
    // A loop through group boundaries ends; a link from a missing node is dangling.
    const Material_maker_left_out_link* cycle = find_link(result.report, "G", "c");
    ASSERT_NE(cycle, nullptr);
    EXPECT_EQ(cycle->reason, Material_maker_link_reason::dangling);
    const Material_maker_left_out_link* missing = find_link(result.report, "G", "c2");
    ASSERT_NE(missing, nullptr);
    EXPECT_EQ(missing->reason, Material_maker_link_reason::dangling);
    std::size_t malformed_links = 0;
    for (const Material_maker_left_out_link& link : result.report.left_out_links) {
        malformed_links += (link.reason == Material_maker_link_reason::malformed) ? 1 : 0;
    }
    EXPECT_EQ(malformed_links, 2u); // "bad" and the compact port "x"

    // Groups nested deeper than the limit are refused without recursing further.
    nlohmann::json deep = nlohmann::json{{"name", "leaf"}, {"type", "uniform"}};
    for (int i = 0; i < 100; ++i) {
        deep = nlohmann::json{{"name", fmt::format("g{}", i)}, {"type", "graph"}, {"nodes", nlohmann::json::array({deep})}};
    }
    Material_maker_import_options flatten_options = options();
    flatten_options.groups = Material_maker_group_mode::flatten;
    const Material_maker_import_result deep_result = import_material_maker_graph(nlohmann::json{{"nodes", nlohmann::json::array({deep})}}, flatten_options);
    ASSERT_TRUE(deep_result.error.empty());
    ASSERT_EQ(deep_result.report.left_out.size(), 1u);
    EXPECT_EQ(deep_result.report.left_out[0].reason, Material_maker_left_out_reason::malformed);
}

TEST(Material_maker_import_structure, real_node_named_as_an_inline_graph)
{
    const Material_maker_import_result result = import_flattened_json(R"({"nodes": [
        {"name": "G", "type": "graph", "nodes": [{"name": "u", "type": "uniform"}]},
        {"name": "G", "type": "colorize"}
    ]})");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const Material_maker_left_out_node* duplicate = find_left_out(result.report, "G");
    ASSERT_NE(duplicate, nullptr);
    EXPECT_EQ(duplicate->reason, Material_maker_left_out_reason::malformed);
    EXPECT_EQ(duplicate->mm_type, "colorize");
    EXPECT_EQ(count_type(result.texture_graph, "uniform"), 1);
}

} // namespace editor

