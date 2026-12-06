#include "texture_graph/material_maker_import.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

namespace {

using erhe::texgen::Value_type;

auto read_text(const std::filesystem::path& path) -> std::string
{
    std::ifstream file{path, std::ios::binary};
    std::stringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

// The library groups, read from the repository's library directory.
auto library_lookup() -> std::function<const nlohmann::json*(std::string_view)>
{
    std::shared_ptr<std::map<std::string, nlohmann::json>> cache = std::make_shared<std::map<std::string, nlohmann::json>>();
    return [cache](const std::string_view name) -> const nlohmann::json* {
        const std::string key{name};
        std::map<std::string, nlohmann::json>::iterator i = cache->find(key);
        if (i == cache->end()) {
            const std::filesystem::path path = std::filesystem::path{ERHE_TEXTURE_LIBRARY_DIR} / (key + ".json");
            nlohmann::json asset = std::filesystem::exists(path) ? nlohmann::json::parse(read_text(path), nullptr, false) : nlohmann::json{};
            i = cache->emplace(key, std::move(asset)).first;
        }
        return (i->second.is_object()) ? &i->second : nullptr;
    };
}

auto options() -> Material_maker_import_options
{
    Material_maker_import_options result;
    result.name               = "Imported";
    result.find_library_group = library_lookup();
    return result;
}

auto import_fixture(const std::string& name) -> Material_maker_import_result
{
    return import_material_maker_graph_text(read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / name), options());
}

auto import_json(const std::string& text) -> Material_maker_import_result
{
    return import_material_maker_graph_text(text, options());
}

// Index of the node of a type at a canvas position, or -1.
auto find_node(const nlohmann::json& graph, const std::string& type, const double x, const double y) -> int
{
    const nlohmann::json& nodes = graph.at("nodes");
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if ((nodes[i].at("type") == type) && (nodes[i].at("x").get<double>() == x) && (nodes[i].at("y").get<double>() == y)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

auto count_type(const nlohmann::json& graph, const std::string& type) -> int
{
    const nlohmann::json& nodes = graph.at("nodes");
    return static_cast<int>(std::count_if(nodes.begin(), nodes.end(), [&type](const nlohmann::json& node) { return node.at("type") == type; }));
}

auto has_link(const nlohmann::json& graph, const int source, const int source_slot, const int sink, const int sink_slot) -> bool
{
    for (const nlohmann::json& link : graph.at("links")) {
        if (
            (link.at("source_node") == source) && (link.at("source_slot") == source_slot) &&
            (link.at("sink_node") == sink) && (link.at("sink_slot") == sink_slot)
        ) {
            return true;
        }
    }
    return false;
}

// The node that the link into (sink, sink_slot) comes from, or -1.
auto source_of(const nlohmann::json& graph, const int sink, const int sink_slot) -> int
{
    for (const nlohmann::json& link : graph.at("links")) {
        if ((link.at("sink_node") == sink) && (link.at("sink_slot") == sink_slot)) {
            return link.at("source_node").get<int>();
        }
    }
    return -1;
}

auto parameters_of(const nlohmann::json& graph, const int node) -> const nlohmann::json&
{
    return graph.at("nodes").at(static_cast<std::size_t>(node)).at("parameters");
}

auto find_left_out(const Material_maker_import_report& report, const std::string& name) -> const Material_maker_left_out_node*
{
    for (const Material_maker_left_out_node& node : report.left_out) {
        if (node.name == name) {
            return &node;
        }
    }
    return nullptr;
}

auto find_link(const Material_maker_import_report& report, const std::string& from, const std::string& to) -> const Material_maker_left_out_link*
{
    for (const Material_maker_left_out_link& link : report.left_out_links) {
        if ((link.from == from) && (link.to == to)) {
            return &link;
        }
    }
    return nullptr;
}

auto has_note(const Material_maker_import_report& report, const std::string& node, const std::string& text_part) -> bool
{
    return std::any_of(report.notes.begin(), report.notes.end(), [&](const Material_maker_note& note) {
        return (note.node == node) && (note.text.find(text_part) != std::string::npos);
    });
}

auto is_approximate(const Material_maker_import_report& report, const std::string& name) -> bool
{
    return std::any_of(report.approximate.begin(), report.approximate.end(), [&name](const Material_maker_approximate_node& node) {
        return (node.name == name) && !node.reason.empty();
    });
}

class Pins
{
public:
    std::vector<Value_type> inputs;
    std::vector<Value_type> outputs;
};

auto value_type_of(const std::string& name) -> Value_type
{
    for (unsigned int i = 0; i < erhe::texgen::value_type_count; ++i) {
        if (name == erhe::texgen::value_type_name(static_cast<Value_type>(i))) {
            return static_cast<Value_type>(i);
        }
    }
    return Value_type::rgba;
}

auto pins_of(const std::string& type) -> std::optional<Pins>
{
    if (const erhe::texgen::Node_descriptor* descriptor = get_texture_node_descriptor(type); descriptor != nullptr) {
        Pins pins;
        for (const erhe::texgen::Input_descriptor& input : descriptor->inputs) {
            pins.inputs.push_back(input.type);
        }
        for (const erhe::texgen::Output_descriptor& output : descriptor->outputs) {
            pins.outputs.push_back(output.type);
        }
        return pins;
    }
    if (type == "material_output") {
        return Pins{.inputs = {
            Value_type::rgba, Value_type::rgb, Value_type::grayscale, Value_type::rgba, Value_type::grayscale, Value_type::rgba,
            Value_type::rgb, Value_type::rgba, Value_type::grayscale, Value_type::rgba, Value_type::rgb, Value_type::rgba
        }};
    }
    if (type == "buffer") {
        return Pins{.inputs = {Value_type::grayscale, Value_type::rgb, Value_type::rgba}, .outputs = {Value_type::grayscale, Value_type::rgb, Value_type::rgba}};
    }
    const std::filesystem::path path = std::filesystem::path{ERHE_TEXTURE_LIBRARY_DIR} / (type + ".json");
    if (!std::filesystem::exists(path)) {
        return std::nullopt;
    }
    const nlohmann::json asset = nlohmann::json::parse(read_text(path));
    std::vector<std::pair<int, Value_type>> inputs;
    std::vector<std::pair<int, Value_type>> outputs;
    for (const nlohmann::json& node : asset.at("nodes")) {
        const std::string node_type = node.at("type").get<std::string>();
        if ((node_type == "group_input") || (node_type == "group_output")) {
            const nlohmann::json& parameters = node.at("parameters");
            ((node_type == "group_input") ? inputs : outputs).emplace_back(parameters.value("order", 0), value_type_of(parameters.value("type", std::string{"rgba"})));
        }
    }
    const auto by_order = [](const std::pair<int, Value_type>& lhs, const std::pair<int, Value_type>& rhs) { return lhs.first < rhs.first; };
    std::stable_sort(inputs.begin(), inputs.end(), by_order);
    std::stable_sort(outputs.begin(), outputs.end(), by_order);
    Pins pins;
    for (const std::pair<int, Value_type>& entry : inputs) {
        pins.inputs.push_back(entry.second);
    }
    for (const std::pair<int, Value_type>& entry : outputs) {
        pins.outputs.push_back(entry.second);
    }
    return pins;
}

// What read_graph_texture_graph() checks: known types, pin slots in range, compatible pin types, one link per input, no cycle.
void expect_loadable(const nlohmann::json& graph, const std::string& what)
{
    ASSERT_EQ(graph.at("version"), 1) << what;
    const nlohmann::json& nodes = graph.at("nodes");
    std::vector<Pins> pins;
    for (const nlohmann::json& node : nodes) {
        const std::optional<Pins> node_pins = pins_of(node.at("type").get<std::string>());
        ASSERT_TRUE(node_pins.has_value()) << what << ": unknown type " << node.at("type");
        ASSERT_TRUE(node.at("parameters").is_object()) << what;
        pins.push_back(node_pins.value());
    }
    std::map<std::pair<int, int>, int> sinks;
    std::vector<std::vector<int>> successors(nodes.size());
    for (const nlohmann::json& link : graph.at("links")) {
        const int source      = link.at("source_node").get<int>();
        const int source_slot = link.at("source_slot").get<int>();
        const int sink        = link.at("sink_node").get<int>();
        const int sink_slot   = link.at("sink_slot").get<int>();
        ASSERT_GE(source, 0) << what;
        ASSERT_GE(sink, 0) << what;
        ASSERT_LT(static_cast<std::size_t>(source), nodes.size()) << what;
        ASSERT_LT(static_cast<std::size_t>(sink), nodes.size()) << what;
        ASSERT_LT(static_cast<std::size_t>(source_slot), pins[source].outputs.size()) << what << " " << link.dump();
        ASSERT_LT(static_cast<std::size_t>(sink_slot), pins[sink].inputs.size()) << what << " " << link.dump();
        EXPECT_TRUE(erhe::texgen::is_link_compatible(pins[source].outputs[source_slot], pins[sink].inputs[sink_slot])) << what << " " << link.dump();
        EXPECT_TRUE(sinks.emplace(std::make_pair(sink, sink_slot), source).second) << what << " two links into " << link.dump();
        successors[source].push_back(sink);
    }
    // Kahn: every node is reached when there is no cycle.
    std::vector<int> in_degree(nodes.size(), 0);
    for (const std::vector<int>& next : successors) {
        for (const int sink : next) {
            ++in_degree[sink];
        }
    }
    std::vector<int> ready;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (in_degree[i] == 0) {
            ready.push_back(static_cast<int>(i));
        }
    }
    std::size_t visited = 0;
    while (!ready.empty()) {
        const int node = ready.back();
        ready.pop_back();
        ++visited;
        for (const int next : successors[node]) {
            if (--in_degree[next] == 0) {
                ready.push_back(next);
            }
        }
    }
    EXPECT_EQ(visited, nodes.size()) << what << ": the links form a cycle";
}

auto descriptor_parameter(const std::string& type, const std::string& name) -> const erhe::texgen::Parameter_descriptor*
{
    const erhe::texgen::Node_descriptor* descriptor = get_texture_node_descriptor(type);
    if (descriptor == nullptr) {
        return nullptr;
    }
    for (const erhe::texgen::Parameter_descriptor& parameter : descriptor->parameters) {
        if (parameter.name == name) {
            return &parameter;
        }
    }
    return nullptr;
}

} // namespace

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
    const int transform = find_node(graph, "transform", 200, -50);
    ASSERT_GE(transform, 0);
    const nlohmann::json& parameters = parameters_of(graph, transform);
    EXPECT_EQ(parameters.at("mode"), 1); // repeat true -> Repeat
    EXPECT_EQ(parameters.at("rotate"), 45.0);
    EXPECT_FALSE(parameters.contains("translate_x")); // an expression keeps erhe's default
    EXPECT_TRUE(has_note(result.report, "transform", "expression"));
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
    EXPECT_TRUE(has_note(unmapped.report, "b", "has no counterpart"));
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

    // bricks.mmg output 2 (y) has no counterpart on bricks3.
    const Material_maker_left_out_link* link = find_link(result.report, "bricks", "Material");
    ASSERT_NE(link, nullptr);
    EXPECT_EQ(link->from_port, 2);
    EXPECT_EQ(link->reason, Material_maker_link_reason::old_output);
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
    EXPECT_EQ(source_of(graph, material, 1), find_node(graph, "transform", 200, -50));  // albedo (rgb pin)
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
        {"mix",           Material_maker_left_out_reason::unported,      {}},
        {"inline_graph",  Material_maker_left_out_reason::unported,      {"Material:4"}},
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
    EXPECT_EQ(link_reasons[Material_maker_link_reason::duplicate], 1);

    EXPECT_TRUE(has_note(report, "a", "'parameters' is not an object"));
    EXPECT_TRUE(has_note(report, "x", "is not a gradient"));
    EXPECT_TRUE(has_note(report, "z", "is not a color"));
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
        complete += result.report.is_complete() ? 1 : 0;
        std::string left_out;
        for (const Material_maker_left_out_node& node : result.report.left_out) {
            left_out += " " + node.mm_type + "(" + c_str(node.reason) + ")";
        }
        testing::Test::RecordProperty(
            path.stem().string(),
            fmt::format(
                "nodes {} -> {}, links {} -> {}, approximate {}, notes {}, left out:{}",
                result.report.source_node_count, result.report.node_count, result.report.source_link_count, result.report.link_count,
                result.report.approximate.size(), result.report.notes.size(), left_out
            )
        );
    }
    testing::Test::RecordProperty("complete", fmt::format("{} of {} examples import whole", complete, files.size()));
}

} // namespace editor
