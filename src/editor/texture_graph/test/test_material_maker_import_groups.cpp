#include "material_maker_import_test_support.hpp"

#include "erhe_graph/node.hpp"

// Inline graphs kept as group nodes (doc/plans/material_maker_import_groups.md G2 - G7).

namespace editor {

namespace {

auto import_fixture_with(const std::string& name, const Material_maker_group_mode mode) -> Material_maker_import_result
{
    Material_maker_import_options import_options = options();
    import_options.groups = mode;
    return import_material_maker_graph_text(read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / name), import_options);
}

auto group_asset(const nlohmann::json& graph, const std::string& name) -> const nlohmann::json&
{
    for (const nlohmann::json& entry : graph.at("groups")) {
        if (entry.at("name") == name) {
            return entry.at("asset");
        }
    }
    ADD_FAILURE() << "no group " << name;
    static const nlohmann::json none = nlohmann::json::object();
    return none;
}

// The indices of the nodes of a type.
auto nodes_of_type(const nlohmann::json& graph, const std::string& type) -> std::vector<int>
{
    std::vector<int> result;
    const nlohmann::json& nodes = graph.at("nodes");
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].at("type") == type) {
            result.push_back(static_cast<int>(i));
        }
    }
    return result;
}

auto find_parameter(const nlohmann::json& asset, const std::string& name) -> const nlohmann::json*
{
    if (!asset.contains("parameters")) {
        return nullptr;
    }
    for (const nlohmann::json& parameter : asset.at("parameters")) {
        if (parameter.at("name") == name) {
            return &parameter;
        }
    }
    return nullptr;
}

// The type of the root node whose type is an embedded group with this label.
auto group_type_by_label(const nlohmann::json& graph, const std::string& label) -> std::string
{
    for (const nlohmann::json& entry : graph.value("groups", nlohmann::json::array())) {
        if (entry.at("asset").value("label", std::string{}) == label) {
            return entry.at("name").get<std::string>();
        }
    }
    return {};
}

auto has_note_text(const Material_maker_import_report& report, const std::string& node, const std::string& text_part) -> bool
{
    return std::any_of(report.notes.begin(), report.notes.end(), [&](const Material_maker_note& note) {
        return (note.node == node) && (note.text.find(text_part) != std::string::npos);
    });
}

} // namespace

TEST(Material_maker_import_groups, ellipse_is_one_group_node)
{
    const Material_maker_import_result result = import_fixture("ellipse.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    expect_loadable(graph, "ellipse");
    EXPECT_EQ(result.report.group_count, 1u);
    EXPECT_EQ(result.report.group_asset_count, 1u);
    ASSERT_EQ(graph.at("groups").size(), 1u);
    const std::string type = graph.at("groups")[0].at("name").get<std::string>();
    EXPECT_TRUE(type.starts_with("mm_group_"));
    const nlohmann::json& asset = group_asset(graph, type);
    EXPECT_EQ(asset.at("label"), "Ellipse");

    // The root: perlin, the group node, the material output.
    const std::vector<int> group_nodes = nodes_of_type(graph, type);
    ASSERT_EQ(group_nodes.size(), 1u);
    const int group = group_nodes[0];
    EXPECT_EQ(count_type(graph, "shape"), 0);
    EXPECT_EQ(count_type(graph, "transform"), 0);
    const nlohmann::json& values = parameters_of(graph, group);
    EXPECT_FLOAT_EQ(values.at("scaleX").get<float>(), 0.2f);
    EXPECT_FLOAT_EQ(values.at("scaleY").get<float>(), 0.84f);
    EXPECT_FLOAT_EQ(values.at("param0").get<float>(), 0.25f);
    const int perlin = nodes_of_type(graph, "perlin").at(0);
    EXPECT_TRUE(has_link(graph, perlin, 0, group, 2));
    const int output = nodes_of_type(graph, "material_output").at(0);
    EXPECT_EQ(source_of(graph, output, 2), group); // metallic

    // Three inputs and one output, in Material Maker's order.
    const std::vector<int> inputs  = nodes_of_type(asset, "group_input");
    const std::vector<int> outputs = nodes_of_type(asset, "group_output");
    ASSERT_EQ(inputs.size(), 3u);
    ASSERT_EQ(outputs.size(), 1u);
    const char* const input_names[] = {"Scale X Map", "Scale Y Map", "Edge Map"};
    for (std::size_t i = 0; i < 3; ++i) {
        const nlohmann::json& parameters = parameters_of(asset, inputs[i]);
        EXPECT_EQ(parameters.at("name"), input_names[i]);
        EXPECT_EQ(parameters.at("type"), "f");
        EXPECT_EQ(parameters.at("order"), i);
    }
    EXPECT_EQ(parameters_of(asset, outputs[0]).at("name"), "Output");
    const Pins pins = pins_of_group_asset(asset);
    EXPECT_EQ(pins.inputs.size(), 3u);
    EXPECT_EQ(pins.outputs.size(), 1u);

    const int shape     = nodes_of_type(asset, "shape").at(0);
    const int transform = nodes_of_type(asset, "transform").at(0);
    EXPECT_TRUE(has_link(asset, shape, 0, transform, 0));
    EXPECT_TRUE(has_link(asset, inputs[2], 0, shape, 1));
    EXPECT_EQ(source_of(asset, outputs[0], 0), transform);

    // The exposed parameters and their targets.
    const nlohmann::json* scale_x = find_parameter(asset, "scaleX");
    const nlohmann::json* scale_y = find_parameter(asset, "scaleY");
    const nlohmann::json* param0  = find_parameter(asset, "param0");
    ASSERT_NE(scale_x, nullptr);
    ASSERT_NE(scale_y, nullptr);
    ASSERT_NE(param0, nullptr);
    EXPECT_EQ(scale_x->at("kind"), "float");
    EXPECT_DOUBLE_EQ(scale_x->at("default").get<double>(), 0.5);
    EXPECT_DOUBLE_EQ(scale_x->at("min").get<double>(), 0.0);
    EXPECT_DOUBLE_EQ(scale_x->at("max").get<double>(), 1.0);
    EXPECT_EQ(scale_x->at("targets"), nlohmann::json::parse(fmt::format(R"([{{"node": {}, "parameter": "scale_x"}}])", transform)));
    EXPECT_EQ(scale_y->at("targets"), nlohmann::json::parse(fmt::format(R"([{{"node": {}, "parameter": "scale_y"}}])", transform)));
    EXPECT_EQ(param0->at("targets"), nlohmann::json::parse(fmt::format(R"([{{"node": {}, "parameter": "edge"}}])", shape)));
    EXPECT_FALSE(param0->contains("kind"));
    // The asset holds the defaults; the group node holds this instance's values.
    EXPECT_FLOAT_EQ(parameters_of(asset, transform).at("scale_x").get<float>(), 0.5f);
}

TEST(Material_maker_import_groups, flatten_mode_flattens)
{
    const Material_maker_import_result result = import_fixture_with("ellipse.ptex", Material_maker_group_mode::flatten);
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_FALSE(result.texture_graph.contains("groups"));
    EXPECT_EQ(result.report.group_count, 0u);
    EXPECT_EQ(result.report.group_asset_count, 0u);
    const int transform = nodes_of_type(result.texture_graph, "transform").at(0);
    EXPECT_FLOAT_EQ(parameters_of(result.texture_graph, transform).at("scale_x").get<float>(), 0.2f);
    EXPECT_FLOAT_EQ(parameters_of(result.texture_graph, transform).at("scale_y").get<float>(), 0.84f);
    expect_loadable(result.texture_graph, "ellipse flattened");
}

TEST(Material_maker_import_groups, nested_shared_and_fallbacks)
{
    const Material_maker_import_result result = import_fixture("groups.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    expect_loadable(graph, "groups");
    const Material_maker_import_report& report = result.report;
    EXPECT_EQ(report.group_count, 4u); // Outer, Inner, Shared1, Shared2
    EXPECT_EQ(report.group_asset_count, 3u);

    // Nesting: Inner is a group node of the Outer asset, whose aval drives Inner's bval.
    const std::string outer = group_type_by_label(graph, "Outer");
    ASSERT_FALSE(outer.empty());
    const nlohmann::json& outer_asset = group_asset(graph, outer);
    std::string inner;
    for (const nlohmann::json& node : outer_asset.at("nodes")) {
        if (node.at("type").get<std::string>().starts_with("mm_group_")) {
            inner = node.at("type").get<std::string>();
        }
    }
    ASSERT_FALSE(inner.empty());
    EXPECT_EQ(nodes_of_type(graph, inner).size(), 0u);
    EXPECT_EQ(group_asset(graph, inner).at("label"), "Graph"); // no label in the file
    const int inner_node = nodes_of_type(outer_asset, inner).at(0);
    const nlohmann::json* aval = find_parameter(outer_asset, "aval");
    ASSERT_NE(aval, nullptr);
    EXPECT_EQ(aval->at("targets"), nlohmann::json::parse(fmt::format(R"([{{"node": {}, "parameter": "bval"}}])", inner_node)));
    EXPECT_FLOAT_EQ(parameters_of(graph, nodes_of_type(graph, outer).at(0)).at("aval").get<float>(), 0.75f);

    // Shared: two instances of one asset, each with its own value.
    const std::string shared = group_type_by_label(graph, "Shared");
    const std::vector<int> shared_nodes = nodes_of_type(graph, shared);
    ASSERT_EQ(shared_nodes.size(), 2u);
    EXPECT_FLOAT_EQ(parameters_of(graph, shared_nodes[0]).at("amount").get<float>(), 0.25f);
    EXPECT_FLOAT_EQ(parameters_of(graph, shared_nodes[1]).at("amount").get<float>(), 0.875f);
    EXPECT_TRUE(has_link(graph, shared_nodes[0], 0, shared_nodes[1], 0));

    // G4: each fallback is flattened with a note naming the reason.
    EXPECT_TRUE(has_note_text(report, "WithMaterial", "material node"));
    EXPECT_TRUE(has_note_text(report, "WithGeometry", "geometry graph"));
    EXPECT_TRUE(has_note_text(report, "WithPortal", "portal 'far_away'"));
    EXPECT_TRUE(has_note_text(report, "With3dPort", "type 'sdf3d'"));
    EXPECT_EQ(result.geometry_graph.is_null(), false); // the flattened sphere
}

TEST(Material_maker_import_groups, geometry_profile_flattens)
{
    // A group whose output is a revolution's profile is flattened, so the geometry graph is flatten mode's.
    const Material_maker_import_result keep = import_fixture("group_profile.ptex");
    const Material_maker_import_result flat = import_fixture_with("group_profile.ptex", Material_maker_group_mode::flatten);
    ASSERT_TRUE(keep.error.empty()) << keep.error;
    EXPECT_TRUE(has_note_text(keep.report, "Profile", "feeds 'revolution', a node of the geometry graph"));
    EXPECT_EQ(keep.report.group_count, 1u); // Kept
    ASSERT_FALSE(keep.geometry_graph.is_null());
    EXPECT_EQ(keep.geometry_graph, flat.geometry_graph);
    EXPECT_TRUE(keep.report.left_out.empty());
    expect_loadable(keep.texture_graph, "group_profile");

    // The repeated link into the material carries nothing: no left-out entry in either mode.
    EXPECT_TRUE(keep.report.left_out_links.empty()) << keep.report.to_json().dump();
    EXPECT_TRUE(flat.report.left_out_links.empty()) << flat.report.to_json().dump();
}

TEST(Material_maker_import_groups, limits_flatten)
{
    // One input more than a node has pins.
    nlohmann::json ports = nlohmann::json::array();
    for (std::size_t i = 0; i <= erhe::graph::max_pin_count; ++i) {
        ports.push_back({{"name", fmt::format("in{}", i)}, {"type", "f"}});
    }
    const nlohmann::json wide = {
        {"nodes", {
            {{"name", "Wide"}, {"type", "graph"}, {"parameters", nlohmann::json::object()}, {"nodes", {
                {{"name", "gen_inputs"}, {"type", "ios"}, {"parameters", nlohmann::json::object()}, {"ports", ports}}
            }}}
        }}
    };
    const Material_maker_import_result wide_result = import_json(wide.dump());
    EXPECT_TRUE(has_note_text(wide_result.report, "Wide", fmt::format("over the group limit of {}", erhe::graph::max_pin_count)));
    EXPECT_EQ(wide_result.report.group_count, 0u);

    // A chain of 10 nested graphs: the innermost 8 are kept, the outer two flattened.
    nlohmann::json graph = {
        {"name", "G9"}, {"type", "graph"}, {"parameters", nlohmann::json::object()},
        {"nodes", {{{"name", "perlin"}, {"type", "perlin"}, {"parameters", nlohmann::json::object()}}}}
    };
    for (int i = 8; i >= 0; --i) {
        graph = {{"name", fmt::format("G{}", i)}, {"type", "graph"}, {"parameters", nlohmann::json::object()}, {"nodes", {graph}}};
    }
    const nlohmann::json deep = {{"nodes", {graph}}};
    const Material_maker_import_result deep_result = import_json(deep.dump());
    ASSERT_TRUE(deep_result.error.empty());
    EXPECT_EQ(deep_result.report.group_count, 8u);
    EXPECT_TRUE(has_note_text(deep_result.report, "G0", "deeper than 8"));
    EXPECT_TRUE(has_note_text(deep_result.report, "G0/G1", "deeper than 8"));
    expect_loadable(deep_result.texture_graph, "deep");

    // Past the flattener's depth limit the innermost graph is left out as in flatten mode.
    nlohmann::json chain = nlohmann::json{{"name", "leaf"}, {"type", "uniform"}};
    for (int i = 0; i < 100; ++i) {
        chain = nlohmann::json{{"name", fmt::format("g{}", i)}, {"type", "graph"}, {"nodes", nlohmann::json::array({chain})}};
    }
    const Material_maker_import_result chain_result = import_material_maker_graph(nlohmann::json{{"nodes", nlohmann::json::array({chain})}}, options());
    ASSERT_TRUE(chain_result.error.empty());
    ASSERT_EQ(chain_result.report.left_out.size(), 1u);
    EXPECT_EQ(chain_result.report.left_out[0].reason, Material_maker_left_out_reason::malformed);
    EXPECT_EQ(chain_result.report.group_count, 8u);
    expect_loadable(chain_result.texture_graph, "chain");
}

TEST(Material_maker_import_groups, hostile_input)
{
    const Material_maker_import_result result = import_fixture("ellipse.ptex");
    const std::string type = result.texture_graph.at("groups")[0].at("name").get<std::string>();

    // A file node named as a group type, or as a port node, imports nothing through the group table.
    nlohmann::json ptex = nlohmann::json::parse(read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / "ellipse.ptex"));
    ptex["nodes"].push_back({{"name", "fake"}, {"type", type}, {"parameters", nlohmann::json::object()}});
    ptex["nodes"][1]["nodes"].push_back({{"name", "gen_inputs:0"}, {"type", "perlin"}, {"parameters", nlohmann::json::object()}});
    const Material_maker_import_result hostile = import_json(ptex.dump());
    ASSERT_TRUE(hostile.error.empty()) << hostile.error;
    const Material_maker_left_out_node* fake = find_left_out(hostile.report, "fake");
    ASSERT_NE(fake, nullptr);
    EXPECT_EQ(fake->reason, Material_maker_left_out_reason::unported);
    const Material_maker_left_out_node* port = find_left_out(hostile.report, "graph_2/gen_inputs:0");
    ASSERT_NE(port, nullptr);
    EXPECT_EQ(port->reason, Material_maker_left_out_reason::malformed);
    expect_loadable(hostile.texture_graph, "hostile");

    // A table whose entries name each other in a cycle, or that takes a descriptor's name, is refused at load.
    nlohmann::json cycle = result.texture_graph.at("groups");
    nlohmann::json other = cycle[0];
    other["name"] = "mm_group_other";
    other["asset"]["nodes"].push_back({{"type", type}, {"parameters", nlohmann::json::object()}, {"x", 0}, {"y", 0}});
    cycle[0]["asset"]["nodes"].push_back({{"type", "mm_group_other"}, {"parameters", nlohmann::json::object()}, {"x", 0}, {"y", 0}});
    cycle.push_back(other);
    Embedded_descriptor_table no_descriptors;
    Embedded_group_table      cycle_table;
    EXPECT_NE(cycle_table.read_json(cycle, no_descriptors).find("contains itself"), std::string::npos);

    const Material_maker_import_result shader = import_json(R"({"nodes": [
        {"name": "s", "type": "shader", "parameters": {}, "shader_model": {"name": "S", "outputs": [{"type": "f", "f": "0.5"}], "parameters": [], "inputs": []}}
    ]})");
    ASSERT_TRUE(shader.texture_graph.contains("descriptors")) << shader.report.to_json().dump();
    Embedded_descriptor_table descriptors;
    ASSERT_TRUE(descriptors.read_json(shader.texture_graph.at("descriptors")).empty());
    nlohmann::json taken = result.texture_graph.at("groups");
    taken[0]["name"] = shader.texture_graph.at("descriptors")[0].at("name");
    Embedded_group_table taken_table;
    EXPECT_NE(taken_table.read_json(taken, descriptors).find("name of a descriptor"), std::string::npos);
}

TEST(Material_maker_import_groups, pins_take_the_crossing_type)
{
    // Material Maker converts nothing at a port (gen_ios.gd): an rgba value through an 'f' port stays rgba.
    const Material_maker_import_result result = import_fixture("group_parameters.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    expect_loadable(graph, "group_parameters");
    const std::string types = group_type_by_label(graph, "Types");
    ASSERT_FALSE(types.empty());
    const nlohmann::json& asset = group_asset(graph, types);
    const std::vector<int> inputs  = nodes_of_type(asset, "group_input");
    const std::vector<int> outputs = nodes_of_type(asset, "group_output");
    ASSERT_EQ(inputs.size(), 2u);
    ASSERT_EQ(outputs.size(), 1u);
    EXPECT_EQ(parameters_of(asset, inputs[0]).at("type"), "rgba");  // colorize links rgba into the declared 'f'
    EXPECT_EQ(parameters_of(asset, inputs[1]).at("type"), "rgb");   // unlinked: the declared type
    EXPECT_EQ(parameters_of(asset, outputs[0]).at("type"), "rgba"); // the inner blend's type
    EXPECT_EQ(count_type(asset, "rgba_to_fill") + count_type(asset, "fill_to_rgba"), 0);
    // The asset written is the retyped one only.
    EXPECT_EQ(result.report.group_asset_count, graph.at("groups").size());
    EXPECT_EQ(result.report.group_count, 2u);
}

TEST(Material_maker_import_groups, chain_of_groups_passes_the_type_on)
{
    // Ten sibling groups, each an 'f' port passing its input on: colorize's rgba crosses every one. The file
    // lists them downstream first, so node order alone would take ten passes.
    nlohmann::json nodes = nlohmann::json::array({
        {{"name", "perlin"}, {"type", "perlin"}, {"parameters", nlohmann::json::object()}},
        {{"name", "colorize"}, {"type", "colorize"}, {"parameters", nlohmann::json::object()}}
    });
    nlohmann::json connections = nlohmann::json::array({{{"from", "perlin"}, {"from_port", 0}, {"to", "colorize"}, {"to_port", 0}}});
    std::string previous = "colorize";
    for (int i = 0; i < 10; ++i) {
        const std::string name = fmt::format("G{}", i);
        nodes.insert(nodes.begin() + 2, nlohmann::json{
            {"name", name}, {"type", "graph"}, {"label", "Pass"}, {"parameters", nlohmann::json::object()},
            {"nodes", {
                {{"name", "gen_inputs"},  {"type", "ios"}, {"parameters", nlohmann::json::object()}, {"ports", {{{"name", "in"},  {"type", "f"}}}}},
                {{"name", "gen_outputs"}, {"type", "ios"}, {"parameters", nlohmann::json::object()}, {"ports", {{{"name", "out"}, {"type", "f"}}}}}
            }},
            {"connections", {{{"from", "gen_inputs"}, {"from_port", 0}, {"to", "gen_outputs"}, {"to_port", 0}}}}
        });
        connections.push_back({{"from", previous}, {"from_port", 0}, {"to", name}, {"to_port", 0}});
        previous = name;
    }
    const Material_maker_import_result result = import_json(nlohmann::json{{"nodes", nodes}, {"connections", connections}}.dump());
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    expect_loadable(graph, "chain");
    EXPECT_EQ(result.report.group_count, 10u);
    std::size_t instances = 0;
    for (const nlohmann::json& node : graph.at("nodes")) {
        const std::string type = node.at("type").get<std::string>();
        if (!type.starts_with("mm_group_")) {
            continue;
        }
        ++instances;
        const Pins pins = pins_of_group_asset(group_asset(graph, type));
        ASSERT_EQ(pins.inputs.size(), 1u);
        ASSERT_EQ(pins.outputs.size(), 1u);
        EXPECT_EQ(pins.inputs[0],  erhe::texgen::Value_type::rgba);
        EXPECT_EQ(pins.outputs[0], erhe::texgen::Value_type::rgba);
    }
    EXPECT_EQ(instances, 10u);
    EXPECT_EQ(graph.at("groups").size(), 1u); // every instance shares the rgba asset
}

TEST(Material_maker_import_groups, widget_values_and_internal_remotes)
{
    const Material_maker_import_result result = import_fixture("group_parameters.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    const std::string types = group_type_by_label(graph, "Types");
    const nlohmann::json& asset = group_asset(graph, types);
    // gen_remote.gd _enter_tree(): the graph's value, else the remote's, else the widget's default.
    const nlohmann::json& values = parameters_of(graph, nodes_of_type(graph, types).at(0));
    EXPECT_FLOAT_EQ(values.at("a").get<float>(), 0.3f);
    EXPECT_FLOAT_EQ(values.at("b").get<float>(), 0.6f);
    // An internal remote is no interface; its linked value reaches its target.
    EXPECT_EQ(find_parameter(asset, "k"), nullptr);
    ASSERT_NE(find_parameter(asset, "a"), nullptr);
    const std::vector<int> blends = nodes_of_type(asset, "blend");
    ASSERT_EQ(blends.size(), 2u);
    bool internal_applied = false;
    for (const int blend : blends) {
        internal_applied = internal_applied || (parameters_of(asset, blend).at("amount1") == 0.125f);
    }
    EXPECT_TRUE(internal_applied);
}

TEST(Material_maker_import_groups, config_and_linked_controls_on_switch_and_buffer)
{
    const Material_maker_import_result result = import_fixture("group_parameters.ptex");
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& graph = result.texture_graph;
    const std::string switches = group_type_by_label(graph, "Switches");
    ASSERT_FALSE(switches.empty());
    const nlohmann::json& asset = group_asset(graph, switches);
    const int switch_node = nodes_of_type(asset, "switch").at(0);
    const int buffer_node = nodes_of_type(asset, "buffer").at(0);

    const nlohmann::json* mode = find_parameter(asset, "mode");
    ASSERT_NE(mode, nullptr);
    EXPECT_EQ(mode->at("default"), 0); // the remote's value
    const nlohmann::json& configurations = mode->at("configurations");
    ASSERT_EQ(configurations.size(), 2u);
    EXPECT_EQ(configurations[0].at("label"), "A");
    EXPECT_EQ(configurations[0].at("values"), nlohmann::json::parse(fmt::format(
        R"([{{"node": {0}, "parameter": "source", "value": 0}}, {{"node": {1}, "parameter": "size", "value": 256}}])", switch_node, buffer_node
    )));
    EXPECT_EQ(configurations[1].at("values"), nlohmann::json::parse(fmt::format(
        R"([{{"node": {0}, "parameter": "source", "value": 1}}, {{"node": {1}, "parameter": "format", "value": "float32"}}])", switch_node, buffer_node
    )));

    const nlohmann::json* res = find_parameter(asset, "res");
    ASSERT_NE(res, nullptr);
    EXPECT_EQ(res->at("targets"), nlohmann::json::parse(fmt::format(R"([{{"node": {}, "parameter": "size", "map": "pow2"}}])", buffer_node)));
    EXPECT_EQ(res->at("kind"), "size");
    EXPECT_EQ(res->at("default"), 9);

    const nlohmann::json& values = parameters_of(graph, nodes_of_type(graph, switches).at(0));
    EXPECT_EQ(values.at("mode"), 1);
    EXPECT_EQ(values.at("res"), 10);
    expect_loadable(graph, "switches");
}

TEST(Material_maker_import_groups, a_size_beyond_every_integer_is_the_largest_one)
{
    std::string       text = read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / "group_parameters.ptex");
    const std::string size = R"("widget": "size", "value": 8)";
    const std::size_t at   = text.find(size);
    ASSERT_NE(at, std::string::npos);
    text.replace(at, size.size(), R"("widget": "size", "value": 1e300)");
    const Material_maker_import_result result = import_json(text);
    ASSERT_TRUE(result.error.empty()) << result.error;
    const nlohmann::json& asset = group_asset(result.texture_graph, group_type_by_label(result.texture_graph, "Switches"));
    EXPECT_EQ(find_parameter(asset, "mode")->at("configurations")[0].at("values")[1].at("value"), 2048);
}

TEST(Material_maker_import_groups, library_nesting_counts)
{
    // mwf_output is a library group 3 deep: with 5 kept graphs around it the outermost would nest 9 deep.
    nlohmann::json graph = {
        {"name", "G5"}, {"type", "graph"}, {"parameters", nlohmann::json::object()},
        {"nodes", {{{"name", "output"}, {"type", "mwf_output"}, {"parameters", nlohmann::json::object()}}}}
    };
    for (int i = 4; i >= 0; --i) {
        graph = {{"name", fmt::format("G{}", i)}, {"type", "graph"}, {"parameters", nlohmann::json::object()}, {"nodes", {graph}}};
    }
    const Material_maker_import_result result = import_json(nlohmann::json{{"nodes", {graph}}}.dump());
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_EQ(result.report.group_count, 5u);
    EXPECT_TRUE(has_note_text(result.report, "G0", "deeper than 8"));
    expect_loadable(result.texture_graph, "library nesting");
}

TEST(Embedded_group_limits, deep_chain_is_refused_without_recursing)
{
    nlohmann::json groups = nlohmann::json::array();
    for (int i = 0; i < 20000; ++i) {
        const nlohmann::json node  = {{"type", fmt::format("g{}", i + 1)}, {"parameters", nlohmann::json::object()}};
        const nlohmann::json asset = {{"version", 1}, {"nodes", nlohmann::json::array({node})}};
        groups.push_back({{"name", fmt::format("g{}", i)}, {"asset", asset}});
    }
    Embedded_descriptor_table descriptors;
    Embedded_group_table      table;
    const std::string refusal = table.read_json(groups, descriptors);
    EXPECT_NE(refusal.find("deeper than 8"), std::string::npos) << refusal;
}

TEST(Embedded_group_limits, instantiated_node_budget)
{
    // Eight levels of 16 instances each instantiate 16^8 nodes from a small table.
    nlohmann::json groups = nlohmann::json::array();
    for (int i = 0; i < 8; ++i) {
        nlohmann::json nodes = nlohmann::json::array();
        for (int j = 0; j < 16; ++j) {
            nodes.push_back({{"type", (i < 7) ? fmt::format("g{}", i + 1) : std::string{"perlin"}}, {"parameters", nlohmann::json::object()}});
        }
        groups.push_back({{"name", fmt::format("g{}", i)}, {"asset", {{"version", 1}, {"nodes", nodes}}}});
    }
    Embedded_descriptor_table descriptors;
    Embedded_group_table      table;
    ASSERT_TRUE(table.read_json(groups, descriptors).empty());
    EXPECT_GT(count_instantiated_nodes({"g0"}, table), texture_graph_max_instantiated_nodes);
    EXPECT_EQ(count_instantiated_nodes({"g6", "perlin"}, table), 1u + 16u + (16u * 16u) + 1u);
}

TEST(Embedded_group_limits, one_name_two_assets_is_refused)
{
    const Material_maker_import_result result = import_fixture("ellipse.ptex");
    Embedded_descriptor_table descriptors;
    Embedded_group_table      table;
    ASSERT_TRUE(table.read_json(result.texture_graph.at("groups"), descriptors).empty());
    Embedded_group other = *table.get_entries().front();
    other.asset["label"] = "Other";
    std::string refusal;
    EXPECT_FALSE(table.add(std::make_shared<const Embedded_group>(std::move(other)), refusal));
    EXPECT_NE(refusal.find("differs"), std::string::npos);
}

} // namespace editor
