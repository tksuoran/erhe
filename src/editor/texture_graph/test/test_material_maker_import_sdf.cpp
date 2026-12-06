#include "texture_graph/test/material_maker_import_test_support.hpp"

#include "texture_graph/material_maker_type_map.hpp"

#include "erhe_sdf/sdf_descriptor.hpp"

// The 3D SDF nodes of a .ptex in the geometry graph and the bridge to it (doc/plans/material_maker_import.md
// D17 - D19, R8, R9).

namespace editor {

namespace {

// Index of the geometry node of a type at a canvas position, or -1.
auto find_geo(const nlohmann::json& graph, const std::string& type, const double x, const double y) -> int
{
    return find_node(graph, type, x, y);
}

auto make_ptex(const nlohmann::json& nodes, const nlohmann::json& connections) -> std::string
{
    return nlohmann::json{{"nodes", nodes}, {"connections", connections}}.dump();
}

auto mm_node(const std::string& name, const std::string& type, const double x, const nlohmann::json& parameters) -> nlohmann::json
{
    return nlohmann::json{{"name", name}, {"type", type}, {"node_position", {{"x", x}, {"y", 0.0}}}, {"parameters", parameters}};
}

auto mm_link(const std::string& from, const int from_port, const std::string& to, const int to_port) -> nlohmann::json
{
    return nlohmann::json{{"from", from}, {"from_port", from_port}, {"to", to}, {"to_port", to_port}};
}

} // namespace

TEST(Material_maker_import_sdf, bridge)
{
    const Material_maker_import_result result = import_fixture("sdf.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "sdf");
    ASSERT_TRUE(result.geometry_graph.is_object());
    expect_geometry_loadable(result.geometry_graph, "sdf");
    const Material_maker_import_report& report = result.report;
    EXPECT_TRUE(report.left_out.empty()) << report.to_json().dump();
    EXPECT_TRUE(report.left_out_links.empty()) << report.to_json().dump();
    EXPECT_TRUE(report.is_complete()) << report.to_json().dump();
    EXPECT_EQ(report.geometry_node_count, result.geometry_graph.at("nodes").size());
    EXPECT_EQ(report.geometry_link_count, result.geometry_graph.at("links").size());

    // raymarching: sdf_render in the texture graph, an sdf_function_output named after it in the geometry graph.
    const nlohmann::json& texture  = result.texture_graph;
    const nlohmann::json& geometry = result.geometry_graph;
    const int render = find_node(texture, "sdf_render", 400, 0);
    ASSERT_GE(render, 0);
    const nlohmann::json& render_parameters = parameters_of(texture, render);
    EXPECT_EQ(render_parameters.at("graph_mesh"), "Imported SDF");
    EXPECT_EQ(render_parameters.at("output"), "raymarching");
    EXPECT_EQ(render_parameters.at("flip_v"), false); // R8
    const int output = find_geo(geometry, "sdf_function_output", 400, 0);
    ASSERT_GE(output, 0);
    EXPECT_EQ(parameters_of(geometry, output).at("name"), "raymarching");
    const int material = find_node(texture, "material_output", 800, 0);
    ASSERT_GE(material, 0);
    EXPECT_TRUE(has_link(texture, render, 1, material, 6)); // the normal
    EXPECT_EQ(source_of(texture, find_node(texture, "colorize", 600, -100), 0), render);

    // Operand order: sdf3dc_sub(in1, in2) is in2 minus in1, erhe's a minus b, so in1 is b (slot 1) and in2 a (slot 0).
    const int subtract = find_geo(geometry, "sdf3d_boolean", -200, -150);
    const int color_a  = find_geo(geometry, "sdf3d_color", -400, -200);
    const int color_b  = find_geo(geometry, "sdf3d_color", -400, -100);
    ASSERT_GE(subtract, 0);
    EXPECT_EQ(parameters_of(geometry, subtract).at("op"), 1);
    EXPECT_TRUE(has_link(geometry, color_a, 0, subtract, 1));
    EXPECT_TRUE(has_link(geometry, color_b, 0, subtract, 0));

    // R9: 0 for uncolored shapes, then 0.25 and 0.75; the table returns the original values.
    EXPECT_EQ(parameters_of(geometry, color_a).at("id"), 1);
    EXPECT_EQ(parameters_of(geometry, color_b).at("id"), 2);
    EXPECT_EQ(render_parameters.at("color_index_0").get<float>(), 0.0f);
    EXPECT_EQ(render_parameters.at("color_index_1").get<float>(), 0.25f);
    EXPECT_EQ(render_parameters.at("color_index_2").get<float>(), 0.75f);

    // sdf3d_revolution.mmg is axis Z of the 2 variant; a profile that feeds only it is in the geometry graph only.
    const int revolution = find_geo(geometry, "sdf3d_revolution", -200, 50);
    ASSERT_GE(revolution, 0);
    EXPECT_EQ(parameters_of(geometry, revolution).at("axis"), 2);
    const int circle = find_geo(geometry, "sdf2d_circle", -400, 50);
    ASSERT_GE(circle, 0);
    EXPECT_EQ(parameters_of(geometry, circle).at("r").get<float>(), 0.08f);
    EXPECT_TRUE(has_link(geometry, circle, 0, revolution, 0));
    EXPECT_EQ(count_type(texture, "sdcircle"), 0);
    // A profile that also feeds a texture node is in both graphs.
    const int extrusion = find_geo(geometry, "sdf3d_extrusion", -200, 200);
    const int ngon      = find_geo(geometry, "sdf2d_ngon", -400, 200);
    ASSERT_GE(ngon, 0);
    EXPECT_TRUE(has_link(geometry, ngon, 0, extrusion, 0));
    EXPECT_EQ(parameters_of(geometry, ngon).at("n").get<float>(), 6.0f);
    const int texture_ngon = find_node(texture, "sdngon", -400, 200);
    ASSERT_GE(texture_ngon, 0);
    EXPECT_EQ(source_of(texture, find_node(texture, "sdshow", 400, 300), 0), texture_ngon);

    EXPECT_TRUE(has_link(geometry, find_geo(geometry, "sdf3d_boolean", 300, 0), 0, output, 0));
}

// A parameter a node does not store takes the .mmg default, not erhe's (box 0.3 / 0.25 / 0.25 / 0.01, op 0).
TEST(Material_maker_import_sdf, material_maker_defaults)
{
    const nlohmann::json nodes = nlohmann::json::array({
        mm_node("box", "sdf3d_box", 0.0, nlohmann::json::object()),
        mm_node("boolean", "sdf3d_boolean", 100.0, nlohmann::json::object())
    });
    const Material_maker_import_result result = import_json(make_ptex(nodes, nlohmann::json::array({mm_link("box", 0, "boolean", 0)})));
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_geometry_loadable(result.geometry_graph, "defaults");
    const nlohmann::json& box = parameters_of(result.geometry_graph, find_geo(result.geometry_graph, "sdf3d_box", 0, 0));
    EXPECT_EQ(box.at("sx").get<float>(), 0.5f);
    EXPECT_EQ(box.at("sz").get<float>(), 0.5f);
    EXPECT_EQ(box.at("r").get<float>(), 0.5f);
    EXPECT_EQ(parameters_of(result.geometry_graph, find_geo(result.geometry_graph, "sdf3d_boolean", 100, 0)).at("op"), 2);
}

TEST(Material_maker_import_sdf, no_geometry_graph_without_3d_nodes)
{
    const Material_maker_import_result result = import_fixture("basic.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_TRUE(result.geometry_graph.is_null());
    EXPECT_EQ(result.report.geometry_node_count, 0u);
}

TEST(Material_maker_import_sdf, ninth_color_value_shares_the_nearest_id)
{
    nlohmann::json nodes = nlohmann::json::array();
    nlohmann::json connections = nlohmann::json::array();
    nodes.push_back(mm_node("sphere", "sdf3d_sphere", 0.0, nlohmann::json::object()));
    // Nine distinct non-zero values: 0.1 ... 0.9; id 0 keeps 0, ids 1 - 7 take 0.1 - 0.7.
    for (int i = 1; i <= 9; ++i) {
        const std::string name = fmt::format("color{}", i);
        nodes.push_back(mm_node(name, "sdf3d_color", 100.0 * i, {{"c", 0.1 * i}}));
        connections.push_back(mm_link("sphere", 0, name, 0));
    }
    nodes.push_back(mm_node("raymarching", "raymarching", 2000.0, nlohmann::json::object()));
    connections.push_back(mm_link("color9", 0, "raymarching", 0));
    const Material_maker_import_result result = import_json(make_ptex(nodes, connections));
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_geometry_loadable(result.geometry_graph, "colors");
    const nlohmann::json& geometry = result.geometry_graph;
    EXPECT_EQ(parameters_of(geometry, find_geo(geometry, "sdf3d_color", 100, 0)).at("id"), 1);
    EXPECT_EQ(parameters_of(geometry, find_geo(geometry, "sdf3d_color", 700, 0)).at("id"), 7);
    EXPECT_EQ(parameters_of(geometry, find_geo(geometry, "sdf3d_color", 800, 0)).at("id"), 7);
    EXPECT_EQ(parameters_of(geometry, find_geo(geometry, "sdf3d_color", 900, 0)).at("id"), 7);
    EXPECT_TRUE(has_dropped(result.report, "color8", "c", "shares id 7"));
    EXPECT_TRUE(has_dropped(result.report, "color9", "c", "shares id 7"));
    EXPECT_FALSE(has_dropped(result.report, "color7", "c", ""));
    EXPECT_FALSE(result.report.is_complete());
    const nlohmann::json& render = parameters_of(result.texture_graph, find_node(result.texture_graph, "sdf_render", 2000, 0));
    EXPECT_NEAR(render.at("color_index_7").get<double>(), 0.7, 1e-6);
}

TEST(Material_maker_import_sdf, color_value_outside_the_table_range_is_reported)
{
    nlohmann::json nodes = nlohmann::json::array();
    nlohmann::json connections = nlohmann::json::array();
    nodes.push_back(mm_node("sphere", "sdf3d_sphere", 0.0, nlohmann::json::object()));
    nodes.push_back(mm_node("inside", "sdf3d_color", 100.0, {{"c", 0.5}}));
    nodes.push_back(mm_node("outside", "sdf3d_color", 200.0, {{"c", 12.0}}));
    connections.push_back(mm_link("sphere", 0, "inside", 0));
    connections.push_back(mm_link("sphere", 0, "outside", 0));
    nodes.push_back(mm_node("raymarching", "raymarching", 2000.0, nlohmann::json::object()));
    connections.push_back(mm_link("outside", 0, "raymarching", 0));
    const Material_maker_import_result result = import_json(make_ptex(nodes, connections));
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_TRUE(has_dropped(result.report, "outside", "c", "outside sdf_render's color_index range"));
    EXPECT_FALSE(has_dropped(result.report, "inside", "c", ""));
    EXPECT_FALSE(result.report.is_complete());
}

TEST(Material_maker_import_sdf, color_v_is_one_color_node_per_port)
{
    nlohmann::json nodes = nlohmann::json::array({
        mm_node("a", "sdf3d_sphere", 0.0, nlohmann::json::object()),
        mm_node("b", "sdf3d_box", 0.0, nlohmann::json::object()),
        mm_node("colors", "sdf3d_color_v", 100.0, {{"c1", 0.5}, {"c2", 0.0}}),
        mm_node("union", "sdf3d_boolean", 200.0, {{"op", 0}}),
        mm_node("raymarching", "raymarching", 300.0, nlohmann::json::object())
    });
    nodes[2]["generic_size"] = 2;
    nodes[1]["node_position"]["y"] = 100.0;
    const nlohmann::json connections = nlohmann::json::array({
        mm_link("a", 0, "colors", 0), mm_link("b", 0, "colors", 1),
        mm_link("colors", 0, "union", 0), mm_link("colors", 1, "union", 1),
        mm_link("union", 0, "raymarching", 0)
    });
    const Material_maker_import_result result = import_json(make_ptex(nodes, connections));
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_geometry_loadable(result.geometry_graph, "color_v");
    EXPECT_TRUE(result.report.is_complete()) << result.report.to_json().dump();
    const nlohmann::json& geometry = result.geometry_graph;
    EXPECT_EQ(count_type(geometry, "sdf3d_color"), 2);
    const int first  = find_geo(geometry, "sdf3d_color", 100, 0);
    const int second = find_geo(geometry, "sdf3d_color", 100, 80);
    ASSERT_GE(first, 0);
    ASSERT_GE(second, 0);
    EXPECT_EQ(parameters_of(geometry, first).at("id"), 1);
    EXPECT_EQ(parameters_of(geometry, second).at("id"), 0);
    EXPECT_TRUE(has_link(geometry, find_geo(geometry, "sdf3d_sphere", 0, 0), 0, first, 0));
    EXPECT_TRUE(has_link(geometry, find_geo(geometry, "sdf3d_box", 0, 100), 0, second, 0));
    const int boolean = find_geo(geometry, "sdf3d_boolean", 200, 0);
    EXPECT_TRUE(has_link(geometry, first, 0, boolean, 1));
    EXPECT_TRUE(has_link(geometry, second, 0, boolean, 0));
}

TEST(Material_maker_import_sdf, approximate_rows_and_left_out_nodes)
{
    nlohmann::json nodes = nlohmann::json::array({
        mm_node("capsule", "sdf3d_capsule2", 0.0, {{"axis", 1}, {"l", 0.3}, {"r", 0.1}}),
        mm_node("curve", "uniform_greyscale", -100.0, nlohmann::json::object()),
        mm_node("fbm", "sdf3d_fbm2", 100.0, {{"iterations", 4}}),
        mm_node("repeat", "sdf3d_repeat", 200.0, {{"rx", 4}, {"ry", 4}, {"r", 0.5}, {"variations", true}}),
        mm_node("rhombus", "sdrhombus", 300.0, nlohmann::json::object()),
        mm_node("revolution", "sdf3d_revolution2", 400.0, {{"axis", 0}, {"d", 0.2}}),
        mm_node("tex3d", "tex3d_fbm", 500.0, nlohmann::json::object()),
        mm_node("scaled", "sdf3d_scale", 600.0, {{"s", 9.0}}),
        mm_node("union", "sdf3d_boolean_v", 700.0, {{"op1", 0}}),
        mm_node("raymarching", "raymarching", 800.0, nlohmann::json::object()),
        mm_node("colorize", "colorize", 900.0, nlohmann::json::object())
    });
    nodes.push_back(nlohmann::json{
        {"name", "inline3d"}, {"type", "shader"}, {"node_position", {{"x", 1000.0}, {"y", 0.0}}},
        {"shader_model", {{"code", ""}, {"global", ""}, {"instance", ""}, {"name", "Inline"}, {"parameters", nlohmann::json::array()},
                          {"inputs", nlohmann::json::array()}, {"outputs", nlohmann::json::array({{{"sdf3d", "length($uv) - 0.4"}, {"type", "sdf3d"}}})}}}
    });
    const nlohmann::json connections = nlohmann::json::array({
        mm_link("curve", 0, "capsule", 0),        // a texture value into the capsule's profile input
        mm_link("capsule", 0, "fbm", 0),
        mm_link("fbm", 0, "repeat", 0),
        mm_link("rhombus", 0, "revolution", 0),   // a profile erhe has no copy of
        mm_link("revolution", 0, "union", 1),
        mm_link("inline3d", 0, "scaled", 0),
        mm_link("repeat", 0, "union", 0),
        mm_link("union", 0, "raymarching", 0),
        mm_link("raymarching", 0, "colorize", 0),
        mm_link("scaled", 0, "colorize", 0)       // a second link into the input
    });
    const Material_maker_import_result result = import_json(make_ptex(nodes, connections));
    ASSERT_TRUE(result.error.empty()) << result.error;
    expect_loadable(result.texture_graph, "approximate");
    expect_geometry_loadable(result.geometry_graph, "approximate");
    const Material_maker_import_report& report = result.report;
    EXPECT_TRUE(is_approximate(report, "capsule"));
    EXPECT_TRUE(is_approximate(report, "fbm"));
    EXPECT_TRUE(is_approximate(report, "repeat"));
    EXPECT_TRUE(has_note(report, "repeat", "variations"));
    const Material_maker_left_out_link* profile_input = find_link(report, "curve", "capsule");
    ASSERT_NE(profile_input, nullptr);
    const Material_maker_left_out_node* revolution = find_left_out(report, "revolution");
    ASSERT_NE(revolution, nullptr);
    EXPECT_EQ(revolution->reason, Material_maker_left_out_reason::profile);
    EXPECT_EQ(revolution->lost_inputs, std::vector<std::string>{"union:1"});
    const Material_maker_left_out_node* tex3d = find_left_out(report, "tex3d");
    ASSERT_NE(tex3d, nullptr);
    EXPECT_EQ(tex3d->reason, Material_maker_left_out_reason::three_d);
    const Material_maker_left_out_node* inline3d = find_left_out(report, "inline3d");
    ASSERT_NE(inline3d, nullptr);
    EXPECT_EQ(inline3d->reason, Material_maker_left_out_reason::three_d);
    EXPECT_EQ(inline3d->lost_inputs, std::vector<std::string>{"scaled:0"});
    // A value outside erhe's range is clamped and reported.
    EXPECT_TRUE(has_dropped(report, "scaled", "s", "outside erhe's"));
    EXPECT_EQ(parameters_of(result.geometry_graph, find_geo(result.geometry_graph, "sdf3d_scale", 600, 0)).at("s").get<float>(), 5.0f);
    // capsule2: r feeds both end radii.
    const nlohmann::json& capsule = parameters_of(result.geometry_graph, find_geo(result.geometry_graph, "sdf3d_capsule", 0, 0));
    EXPECT_EQ(capsule.at("r0").get<float>(), 0.1f);
    EXPECT_EQ(capsule.at("r1").get<float>(), 0.1f);
    // boolean_v at arity 1: b is erhe's a; the seeds of fbm and repeat are erhe ints.
    const nlohmann::json& geometry = result.geometry_graph;
    EXPECT_TRUE(has_link(geometry, find_geo(geometry, "sdf3d_repeat", 200, 0), 0, find_geo(geometry, "sdf3d_boolean", 700, 0), 0));
    EXPECT_TRUE(parameters_of(geometry, find_geo(geometry, "sdf3d_fbm", 100, 0)).at("seed").is_number_integer());
    EXPECT_FALSE(report.is_complete());
}

// Every geometry row's erhe type is an erhe::sdf descriptor whose input count the row's input map fits.
TEST(Material_maker_import_sdf, geometry_rows_reach_descriptors)
{
    int rows = 0;
    for (const Material_maker_type_row& row : get_material_maker_type_rows()) {
        if (row.graph != Material_maker_graph::geometry) {
            continue;
        }
        ++rows;
        const erhe::sdf::Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(row.erhe_type);
        ASSERT_NE(descriptor, nullptr) << row.mm_type << " -> " << row.erhe_type;
        for (const Material_maker_input_map& input : row.inputs) {
            EXPECT_LT(static_cast<std::size_t>(input.to), descriptor->inputs.size()) << row.mm_type;
        }
        for (const Material_maker_added_value& added : row.added) {
            EXPECT_TRUE(descriptor->find_parameter(added.parameter).has_value()) << row.mm_type << " adds " << added.parameter;
        }
        for (const Material_maker_parameter_rename& rename : row.parameters) {
            if (!rename.to.empty()) {
                EXPECT_TRUE(descriptor->find_parameter(rename.to).has_value()) << row.mm_type << " renames to " << rename.to;
            }
        }
    }
    EXPECT_GE(rows, 40);
}

} // namespace editor
