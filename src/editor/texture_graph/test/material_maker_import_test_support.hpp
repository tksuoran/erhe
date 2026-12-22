#pragma once

#include "texture_graph/embedded_descriptor.hpp"
#include "texture_graph/texture_embedded_group.hpp"
#include "texture_graph/material_maker_import.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"

#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// Helpers of the Material Maker import tests.

namespace editor {

inline auto read_text(const std::filesystem::path& path) -> std::string
{
    std::ifstream file{path, std::ios::binary};
    std::stringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

// The library groups, read from the repository's library directory.
inline auto library_lookup() -> std::function<const nlohmann::json*(std::string_view)>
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

inline auto options() -> Material_maker_import_options
{
    Material_maker_import_options result;
    result.name               = "Imported";
    result.find_library_group = library_lookup();
    return result;
}

inline auto import_fixture(const std::string& name) -> Material_maker_import_result
{
    return import_material_maker_graph_text(read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / name), options());
}

inline auto import_json(const std::string& text) -> Material_maker_import_result
{
    return import_material_maker_graph_text(text, options());
}

// The import of inline graphs flattened into the root (R6, D5).
inline auto import_flattened_json(const std::string& text) -> Material_maker_import_result
{
    Material_maker_import_options flatten_options = options();
    flatten_options.groups = Material_maker_group_mode::flatten;
    return import_material_maker_graph_text(text, flatten_options);
}

inline auto import_flattened_fixture(const std::string& name) -> Material_maker_import_result
{
    return import_flattened_json(read_text(std::filesystem::path{ERHE_TEXTURE_GRAPH_TEST_FIXTURES_DIR} / name));
}

// Index of the node of a type at a Material Maker canvas position, or -1.
inline auto find_node(const nlohmann::json& graph, const std::string& type, const double x, const double y) -> int
{
    const double erhe_x = material_maker_position_scale * x;
    const double erhe_y = material_maker_position_scale * y;
    const nlohmann::json& nodes = graph.at("nodes");
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if ((nodes[i].at("type") == type) && (nodes[i].at("x").get<double>() == erhe_x) && (nodes[i].at("y").get<double>() == erhe_y)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

inline auto count_type(const nlohmann::json& graph, const std::string& type) -> int
{
    const nlohmann::json& nodes = graph.at("nodes");
    return static_cast<int>(std::count_if(nodes.begin(), nodes.end(), [&type](const nlohmann::json& node) { return node.at("type") == type; }));
}

inline auto has_link(const nlohmann::json& graph, const int source, const int source_slot, const int sink, const int sink_slot) -> bool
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
inline auto source_of(const nlohmann::json& graph, const int sink, const int sink_slot) -> int
{
    for (const nlohmann::json& link : graph.at("links")) {
        if ((link.at("sink_node") == sink) && (link.at("sink_slot") == sink_slot)) {
            return link.at("source_node").get<int>();
        }
    }
    return -1;
}

inline auto parameters_of(const nlohmann::json& graph, const int node) -> const nlohmann::json&
{
    return graph.at("nodes").at(static_cast<std::size_t>(node)).at("parameters");
}

inline auto find_left_out(const Material_maker_import_report& report, const std::string& name) -> const Material_maker_left_out_node*
{
    for (const Material_maker_left_out_node& node : report.left_out) {
        if (node.name == name) {
            return &node;
        }
    }
    return nullptr;
}

inline auto find_link(const Material_maker_import_report& report, const std::string& from, const std::string& to) -> const Material_maker_left_out_link*
{
    for (const Material_maker_left_out_link& link : report.left_out_links) {
        if ((link.from == from) && (link.to == to)) {
            return &link;
        }
    }
    return nullptr;
}

inline auto has_note(const Material_maker_import_report& report, const std::string& node, const std::string& text_part) -> bool
{
    return std::any_of(report.notes.begin(), report.notes.end(), [&](const Material_maker_note& note) {
        return (note.node == node) && (note.text.find(text_part) != std::string::npos);
    });
}

// A parameter value the import did not take: an approximate entry naming the parameter.
inline auto has_dropped(const Material_maker_import_report& report, const std::string& node, const std::string& parameter, const std::string& reason_part) -> bool
{
    return std::any_of(report.approximate.begin(), report.approximate.end(), [&](const Material_maker_approximate_node& entry) {
        return (entry.name == node) && (entry.parameter == parameter) && (entry.reason.find(reason_part) != std::string::npos);
    });
}

inline auto is_approximate(const Material_maker_import_report& report, const std::string& name) -> bool
{
    return std::any_of(report.approximate.begin(), report.approximate.end(), [&name](const Material_maker_approximate_node& node) {
        return (node.name == name) && !node.reason.empty();
    });
}

class Pins
{
public:
    std::vector<erhe::texgen::Value_type> inputs{};
    std::vector<erhe::texgen::Value_type> outputs{};
};

inline auto value_type_of(const std::string& name) -> erhe::texgen::Value_type
{
    for (unsigned int i = 0; i < erhe::texgen::value_type_count; ++i) {
        if (name == erhe::texgen::value_type_name(static_cast<erhe::texgen::Value_type>(i))) {
            return static_cast<erhe::texgen::Value_type>(i);
        }
    }
    return erhe::texgen::Value_type::rgba;
}

inline auto pins_of(const std::string& type, std::size_t arity = 1) -> std::optional<Pins>;

inline auto pins_of_descriptor(const erhe::texgen::Node_descriptor& descriptor) -> Pins
{
    Pins pins;
    for (const erhe::texgen::Input_descriptor& input : descriptor.inputs) {
        pins.inputs.push_back(input.type);
    }
    for (const erhe::texgen::Output_descriptor& output : descriptor.outputs) {
        pins.outputs.push_back(output.type);
    }
    return pins;
}

// The pins of a node of a type at its arity (a generic type repeats its ports; arity 1 is the descriptor itself).
inline auto pins_of(const std::string& type, const Embedded_descriptor_table& embedded, const std::size_t arity = 1) -> std::optional<Pins>
{
    if (const std::shared_ptr<const Embedded_descriptor> held = embedded.find(type); held) {
        if ((arity > 1) && held->generic_template.has_value()) {
            return pins_of_descriptor(erhe::texgen::expand_generic(held->generic_template.value(), arity));
        }
        return pins_of_descriptor(held->descriptor);
    }
    return pins_of(type, arity);
}

inline auto pins_of(const std::string& type, const std::size_t arity) -> std::optional<Pins>
{
    if (const erhe::texgen::Node_descriptor* descriptor = get_texture_node_descriptor(type); descriptor != nullptr) {
        const Texture_node_generic_info* generic_info = (arity > 1) ? get_texture_node_generic_info(type) : nullptr;
        if ((generic_info != nullptr) && (arity <= generic_info->get_max_arity())) {
            return pins_of_descriptor(generic_info->above_arity_1[arity - 2]);
        }
        return pins_of_descriptor(*descriptor);
    }
    if (type == "material_output") {
        return Pins{.inputs = {
            erhe::texgen::Value_type::rgba, erhe::texgen::Value_type::rgb, erhe::texgen::Value_type::grayscale, erhe::texgen::Value_type::rgba, erhe::texgen::Value_type::grayscale, erhe::texgen::Value_type::rgba,
            erhe::texgen::Value_type::rgb, erhe::texgen::Value_type::rgba, erhe::texgen::Value_type::grayscale, erhe::texgen::Value_type::rgba, erhe::texgen::Value_type::rgb, erhe::texgen::Value_type::rgba
        }};
    }
    if (type == "iterate_begin") {
        return Pins{.outputs = {erhe::texgen::Value_type::rgba}};
    }
    if (type == "sdf_render") {
        return Pins{.outputs = {erhe::texgen::Value_type::grayscale, erhe::texgen::Value_type::rgb, erhe::texgen::Value_type::grayscale}};
    }
    if (type == "iterate_end") {
        return Pins{.inputs = {erhe::texgen::Value_type::rgba, erhe::texgen::Value_type::rgba}, .outputs = {erhe::texgen::Value_type::rgba}};
    }
    if (type == "buffer") {
        return Pins{.inputs = {erhe::texgen::Value_type::grayscale, erhe::texgen::Value_type::rgb, erhe::texgen::Value_type::rgba}, .outputs = {erhe::texgen::Value_type::grayscale, erhe::texgen::Value_type::rgb, erhe::texgen::Value_type::rgba}};
    }
    const std::filesystem::path path = std::filesystem::path{ERHE_TEXTURE_LIBRARY_DIR} / (type + ".json");
    if (!std::filesystem::exists(path)) {
        return std::nullopt;
    }
    const nlohmann::json asset = nlohmann::json::parse(read_text(path));
    std::vector<std::pair<int, erhe::texgen::Value_type>> inputs;
    std::vector<std::pair<int, erhe::texgen::Value_type>> outputs;
    for (const nlohmann::json& node : asset.at("nodes")) {
        const std::string node_type = node.at("type").get<std::string>();
        if ((node_type == "group_input") || (node_type == "group_output")) {
            const nlohmann::json& parameters = node.at("parameters");
            ((node_type == "group_input") ? inputs : outputs).emplace_back(parameters.value("order", 0), value_type_of(parameters.value("type", std::string{"rgba"})));
        }
    }
    const auto by_order = [](const std::pair<int, erhe::texgen::Value_type>& lhs, const std::pair<int, erhe::texgen::Value_type>& rhs) { return lhs.first < rhs.first; };
    std::stable_sort(inputs.begin(), inputs.end(), by_order);
    std::stable_sort(outputs.begin(), outputs.end(), by_order);
    Pins pins;
    for (const std::pair<int, erhe::texgen::Value_type>& entry : inputs) {
        pins.inputs.push_back(entry.second);
    }
    for (const std::pair<int, erhe::texgen::Value_type>& entry : outputs) {
        pins.outputs.push_back(entry.second);
    }
    return pins;
}

// The pins of a group asset: its group_input / group_output nodes by order.
inline auto pins_of_group_asset(const nlohmann::json& asset) -> Pins
{
    std::vector<std::pair<int, erhe::texgen::Value_type>> inputs;
    std::vector<std::pair<int, erhe::texgen::Value_type>> outputs;
    for (const nlohmann::json& node : asset.at("nodes")) {
        const std::string node_type = node.at("type").get<std::string>();
        if ((node_type == "group_input") || (node_type == "group_output")) {
            const nlohmann::json& parameters = node.at("parameters");
            ((node_type == "group_input") ? inputs : outputs).emplace_back(parameters.value("order", 0), value_type_of(parameters.value("type", std::string{"rgba"})));
        }
    }
    const auto by_order = [](const std::pair<int, erhe::texgen::Value_type>& lhs, const std::pair<int, erhe::texgen::Value_type>& rhs) { return lhs.first < rhs.first; };
    std::stable_sort(inputs.begin(), inputs.end(), by_order);
    std::stable_sort(outputs.begin(), outputs.end(), by_order);
    Pins pins;
    for (const std::pair<int, erhe::texgen::Value_type>& entry : inputs) {
        pins.inputs.push_back(entry.second);
    }
    for (const std::pair<int, erhe::texgen::Value_type>& entry : outputs) {
        pins.outputs.push_back(entry.second);
    }
    return pins;
}

inline void expect_graph_loadable(
    const nlohmann::json&                        graph,
    const Embedded_descriptor_table&             embedded,
    const std::map<std::string, nlohmann::json>& groups,
    const std::string&                           what
);

// What read_graph_texture_graph() checks: known types, pin slots in range, compatible pin types, one link per input, no
// cycle; for each embedded group asset the same, and the group table loads.
inline void expect_loadable(const nlohmann::json& graph, const std::string& what)
{
    ASSERT_EQ(graph.at("version"), 1) << what;
    Embedded_descriptor_table embedded;
    if (graph.contains("descriptors")) {
        const std::string refusal = embedded.read_json(graph.at("descriptors"));
        ASSERT_TRUE(refusal.empty()) << what << ": " << refusal;
    }
    std::map<std::string, nlohmann::json> groups;
    if (graph.contains("groups")) {
        Embedded_group_table table;
        const std::string refusal = table.read_json(graph.at("groups"), embedded);
        ASSERT_TRUE(refusal.empty()) << what << ": " << refusal;
        for (const nlohmann::json& entry : graph.at("groups")) {
            groups[entry.at("name").get<std::string>()] = entry.at("asset");
        }
    }
    expect_graph_loadable(graph, embedded, groups, what);
    for (const auto& [name, asset] : groups) {
        expect_graph_loadable(asset, embedded, groups, what + " group " + name);
    }
}

inline void expect_graph_loadable(
    const nlohmann::json&                        graph,
    const Embedded_descriptor_table&             embedded,
    const std::map<std::string, nlohmann::json>& groups,
    const std::string&                           what
)
{
    ASSERT_EQ(graph.at("version"), 1) << what;
    const nlohmann::json& nodes = graph.at("nodes");
    std::vector<Pins> pins;
    for (const nlohmann::json& node : nodes) {
        const nlohmann::json& node_parameters = node.at("parameters");
        const std::size_t     arity           = node_parameters.contains("arity") ? node_parameters.at("arity").get<std::size_t>() : std::size_t{1};
        const std::string     node_type       = node.at("type").get<std::string>();
        std::optional<Pins>   node_pins;
        if (const std::map<std::string, nlohmann::json>::const_iterator group = groups.find(node_type); group != groups.end()) {
            node_pins = pins_of_group_asset(group->second);
        } else if (node_type == "group_input") {
            node_pins = Pins{.outputs = {value_type_of(node_parameters.at("type").get<std::string>())}};
        } else if (node_type == "group_output") {
            node_pins = Pins{.inputs = {value_type_of(node_parameters.at("type").get<std::string>())}};
        } else {
            node_pins = pins_of(node_type, embedded, arity);
        }
        ASSERT_TRUE(node_pins.has_value()) << what << ": unknown type " << node.at("type");
        ASSERT_TRUE(node.at("parameters").is_object()) << what;
        pins.push_back(node_pins.value());
    }
    // pair_texture_iteration_zones(): each iterate_end pairs with the iterate_begin of its zone.
    for (const nlohmann::json& node : nodes) {
        if (node.at("type") == "iterate_end") {
            const nlohmann::json zone = node.at("parameters").at("zone");
            EXPECT_TRUE(zone.is_number_unsigned()) << what;
            EXPECT_EQ(std::count_if(nodes.begin(), nodes.end(), [&zone](const nlohmann::json& other) {
                return (other.at("type") == "iterate_begin") && (other.at("parameters").at("zone") == zone);
            }), 1) << what << ": zone " << zone;
        }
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

// What read_graph_mesh_graph() checks of an imported geometry graph: erhe::sdf descriptors and sdf_function_output,
// links from output slot 0 into function input slots, one link into a single-link input.
inline void expect_geometry_loadable(const nlohmann::json& graph, const std::string& what)
{
    ASSERT_EQ(graph.at("version"), 1) << what;
    const nlohmann::json& nodes = graph.at("nodes");
    std::vector<const erhe::sdf::Sdf_function_descriptor*> descriptors;
    for (const nlohmann::json& node : nodes) {
        const std::string type = node.at("type").get<std::string>();
        const erhe::sdf::Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(type);
        ASSERT_TRUE((descriptor != nullptr) || (type == "sdf_function_output")) << what << ": unknown type " << type;
        ASSERT_TRUE(node.at("parameters").is_object()) << what;
        if (descriptor != nullptr) {
            for (const auto& [key, value] : node.at("parameters").items()) {
                const std::optional<std::size_t> index = descriptor->find_parameter(key);
                ASSERT_TRUE(index.has_value()) << what << ": " << type << " has no parameter " << key;
                const erhe::sdf::Sdf_parameter_descriptor& parameter = descriptor->parameters[index.value()];
                if ((parameter.type == erhe::sdf::Sdf_parameter_type::float_type) || (parameter.type == erhe::sdf::Sdf_parameter_type::int_type)) {
                    EXPECT_GE(value.get<double>(), parameter.min_value) << what << ": " << type << "." << key;
                    EXPECT_LE(value.get<double>(), parameter.max_value) << what << ": " << type << "." << key;
                }
            }
        }
        descriptors.push_back(descriptor);
    }
    std::map<std::pair<int, int>, int> sinks;
    for (const nlohmann::json& link : graph.at("links")) {
        const int source    = link.at("source_node").get<int>();
        const int sink      = link.at("sink_node").get<int>();
        const int sink_slot = link.at("sink_slot").get<int>();
        ASSERT_GE(source, 0) << what;
        ASSERT_GE(sink, 0) << what;
        ASSERT_LT(static_cast<std::size_t>(source), nodes.size()) << what;
        ASSERT_LT(static_cast<std::size_t>(sink), nodes.size()) << what;
        ASSERT_NE(nodes[source].at("type"), "sdf_function_output") << what;
        EXPECT_EQ(link.at("source_slot"), 0) << what;
        const erhe::sdf::Sdf_function_descriptor* descriptor = descriptors[sink];
        const std::size_t function_inputs = (descriptor != nullptr) ? descriptor->inputs.size() : 1;
        ASSERT_LT(static_cast<std::size_t>(sink_slot), function_inputs) << what << " " << link.dump();
        const bool multi = (descriptor != nullptr) && (descriptor->inputs[sink_slot].link_mode == erhe::sdf::Sdf_link_mode::multi_link);
        EXPECT_TRUE(multi || sinks.emplace(std::make_pair(sink, sink_slot), source).second) << what << " two links into " << link.dump();
    }
}

inline auto descriptor_parameter(const std::string& type, const std::string& name) -> const erhe::texgen::Parameter_descriptor*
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

} // namespace editor
