#include "geometry_graph/geometry_group_file.hpp"

#include "assets/asset_paths.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/faces_nodes.hpp"
#include "geometry_graph/nodes/formula_points_node.hpp"
#include "geometry_graph/nodes/formula_profile_node.hpp"
#include "geometry_graph/nodes/formulas_node.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <span>
#include <sstream>
#include <system_error>
#include <vector>

namespace editor {

namespace {

class Save_record
{
public:
    std::uint64_t                        serial{0};
    std::map<std::string, std::uint64_t> serial_by_file_key; // of the last save of each file
};

[[nodiscard]] auto get_save_record() -> Save_record&
{
    static Save_record s_record;
    return s_record;
}

using json = nlohmann::json;

class Pin_names
{
public:
    std::vector<std::string> inputs;
    std::vector<std::string> outputs;
};

[[nodiscard]] auto get_node_pin_names(const Geometry_graph_node& node) -> Pin_names
{
    Pin_names  names;
    const auto add_names = [](const auto& pins, std::vector<std::string>& out) {
        for (const erhe::graph::Pin& pin : pins) {
            ERHE_VERIFY(std::ranges::find(out, pin.get_name()) == out.end()); // a name tells one pin of a side
            out.emplace_back(pin.get_name());
        }
    };
    add_names(node.get_input_pins(),  names.inputs);
    add_names(node.get_output_pins(), names.outputs);
    return names;
}

// The pins every node of a type has: those of one made once. Empty for a type this build does not make.
[[nodiscard]] auto get_type_pin_names(App_context& context, const std::string& type_name) -> Pin_names
{
    static std::map<std::string, Pin_names> s_pin_names;
    if (const std::map<std::string, Pin_names>::const_iterator known = s_pin_names.find(type_name); known != s_pin_names.end()) {
        return known->second;
    }
    const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(context, type_name);
    return node ? s_pin_names.emplace(type_name, get_node_pin_names(*node)).first->second : Pin_names{};
}

// The names of the pins of a node of a group asset, by slot. Empty where the asset does not tell them.
[[nodiscard]] auto get_pin_names(App_context& context, const json& node) -> Pin_names
{
    const std::string type_name  = node.value("type", std::string{}); // without one the load refuses the node
    const json        parameters = node.value("parameters", json::object());
    Pin_names          names;
    if (parameters.contains("interface")) { // an instance of a group
        Geometry_group_interface pins;
        if (read_saved_geometry_group_interface(parameters["interface"], pins)) {
            for (const Geometry_group_pin& pin : pins.inputs) {
                names.inputs.push_back(pin.name);
            }
            for (const Geometry_group_pin& pin : pins.outputs) {
                names.outputs.push_back(pin.name);
            }
        }
        return names;
    }
    if ((type_name == "group_input") || (type_name == "group_output")) { // the pin of the value is named as its type
        const std::vector<std::string> pin{parameters.value("type", geometry_pin_type_name(Geometry_group_pin{}.key))};
        const bool has_seed = parameters.contains("derive") && !parameters["derive"].is_null();
        return (type_name == "group_input") ? Pin_names{.inputs = has_seed ? std::vector<std::string>{"seed"} : std::vector<std::string>{}, .outputs = pin} : Pin_names{.inputs = pin, .outputs = {}};
    }
    if ((type_name == c_formulas_node_type) || (type_name == c_formula_profile_node_type) || (type_name == c_formula_points_node_type) || (type_name == c_faces_node_type)) { // its inputs and rows are its pins
        const std::shared_ptr<Geometry_graph_node> formulas = make_geometry_graph_node(context, type_name);
        if (parameters.is_object() && formulas->refuse_parameters(parameters).empty()) { // the load tells of others
            formulas->read_parameters(parameters);
        }
        return get_node_pin_names(*formulas);
    }
    return is_geometry_graph_node_type(type_name) ? get_type_pin_names(context, type_name) : names;
}

// Calls visit(link, node index, node, slot key, name key, pin names, "input" or "output") for each end of each link of an
// asset, until one returns a refusal. An end without a node is left to the load, which refuses it.
template <typename Visit>
[[nodiscard]] auto visit_link_ends(App_context& context, json& asset, const Visit& visit) -> std::string
{
    if (!asset.is_object() || !asset.contains("links") || !asset.contains("nodes")) {
        return {};
    }
    const json&            nodes = asset["nodes"];
    std::vector<Pin_names> pin_names;
    for (const json& node : nodes) {
        pin_names.push_back(get_pin_names(context, node));
    }
    for (json& link : asset["links"]) {
        const std::size_t source = read_json_number(link, "source_node", nodes.size());
        const std::size_t sink   = read_json_number(link, "sink_node",   nodes.size());
        if ((source >= nodes.size()) || (sink >= nodes.size())) {
            continue;
        }
        if (std::string refusal = visit(link, source, nodes[source], "source_slot", "source_pin", pin_names[source].outputs, "output"); !refusal.empty()) {
            return refusal;
        }
        if (std::string refusal = visit(link, sink, nodes[sink], "sink_slot", "sink_pin", pin_names[sink].inputs, "input"); !refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

// The asset of the file and those of the groups it holds.
template <typename Visit>
[[nodiscard]] auto visit_file_link_ends(App_context& context, json& root, const Visit& visit) -> std::string
{
    std::string refusal = visit_link_ends(context, root, visit);
    if (root.contains("groups")) {
        for (json& entry : root["groups"]) {
            if (refusal.empty() && entry.is_object() && entry.contains("asset")) {
                refusal = visit_link_ends(context, entry["asset"], visit);
            }
        }
    }
    return refusal;
}

[[nodiscard]] auto write_pin_name(
    json&                           link,
    std::size_t,
    const json&,
    const char* const               slot_key,
    const char* const               name_key,
    const std::vector<std::string>& pin_names,
    const char*
) -> std::string
{
    if (const std::size_t slot = read_json_number(link, slot_key, std::size_t{0}); slot < pin_names.size()) {
        link[name_key] = pin_names[slot];
    }
    return {};
}

// The slot follows the name, which a pin keeps when others are added before it. A file without names has slots alone.
[[nodiscard]] auto take_pin_name(
    json&                           link,
    const std::size_t               node_index,
    const json&                     node,
    const char* const               slot_key,
    const char* const               name_key,
    const std::vector<std::string>& pin_names,
    const char* const               direction
) -> std::string
{
    const json::const_iterator name = link.find(name_key);
    if (name == link.end()) {
        return {};
    }
    const std::vector<std::string>::const_iterator pin = std::ranges::find(pin_names, name->get_ref<const std::string&>());
    if (pin == pin_names.end()) {
        const std::string& type_name = node.at("type").get_ref<const std::string&>();
        if (pin_names.empty() && !is_geometry_graph_node_type(type_name)) {
            return {}; // the load tells of the type
        }
        return fmt::format("a link names the {} pin {} of the node {} ({}), which has no such pin", direction, name->dump(), node_index, type_name);
    }
    link[slot_key] = static_cast<std::size_t>(pin - pin_names.begin());
    link.erase(name_key);
    return {};
}

} // anonymous namespace

auto make_geometry_group_file_text(App_context& context, json root) -> std::string
{
    static_cast<void>(visit_file_link_ends(context, root, write_pin_name)); // it refuses nothing
    return root.dump(4) + '\n';
}

auto make_geometry_group_file_key(const std::string& path) -> std::string
{
    return asset_path_to_string(make_asset_path_key(path));
}

auto parse_geometry_group_file(App_context& context, const std::string& path, const std::string_view bytes, Geometry_group_file& out_file) -> std::string
{
    out_file.root = nlohmann::json::parse(bytes, nullptr, false);
    if (out_file.root.is_discarded() || !out_file.root.is_object()) {
        return fmt::format("group asset '{}' is not valid JSON", path);
    }
    if (!out_file.root.contains("version") || (out_file.root["version"] != 1)) {
        return fmt::format("group asset '{}' is not a version 1 geometry graph", path);
    }
    try {
        if (const std::string refusal = visit_file_link_ends(context, out_file.root, take_pin_name); !refusal.empty()) {
            return fmt::format("group asset '{}': {}", path, refusal);
        }
    } catch (const json::exception& exception) {
        return fmt::format("group asset '{}' is malformed: {}", path, exception.what());
    }
    out_file.hash        = erhe::asset_store::Content_hasher::hash(std::as_bytes(std::span{bytes.data(), bytes.size()}));
    out_file.save_serial = get_geometry_group_save_serial();
    return {};
}

auto read_geometry_group_file(App_context& context, const std::string& path, Geometry_group_file& out_file) -> std::string
{
    std::ifstream stream{find_asset_file(path), std::ios::binary};
    if (!stream) {
        return fmt::format("cannot open group asset '{}'", path);
    }
    std::stringstream buffer;
    buffer << stream.rdbuf();
    return parse_geometry_group_file(context, path, buffer.str(), out_file);
}

auto get_geometry_group_save_serial() -> std::uint64_t
{
    return get_save_record().serial;
}

auto is_geometry_group_file_saved_since(const std::string& path, const std::uint64_t save_serial) -> bool
{
    const Save_record& record = get_save_record();
    if (path.empty() || (record.serial == save_serial)) {
        return false;
    }
    const std::map<std::string, std::uint64_t>::const_iterator i = record.serial_by_file_key.find(make_geometry_group_file_key(path));
    return (i != record.serial_by_file_key.end()) && (i->second > save_serial);
}

void note_geometry_group_file_save(const std::string& path)
{
    Save_record& record = get_save_record();
    ++record.serial;
    record.serial_by_file_key[make_geometry_group_file_key(path)] = record.serial;
}

} // namespace editor
