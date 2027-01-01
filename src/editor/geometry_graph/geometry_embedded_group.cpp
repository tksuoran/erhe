#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "graph_editor/group_boundary.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_graph/node.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <limits>

namespace editor {

namespace {

using json = nlohmann::json;

[[nodiscard]] auto is_number_array(const json& value, const std::size_t size) -> bool
{
    return value.is_array() && (value.size() == size) && std::all_of(value.begin(), value.end(), [](const json& entry) { return is_json_number<float>(entry); });
}

[[nodiscard]] auto make_default_value(const std::size_t key) -> json
{
    switch (key) {
        case Geometry_pin_key::float_value: return json(0.0);
        case Geometry_pin_key::int_value:   return json(0);
        case Geometry_pin_key::bool_value:  return json(false);
        case Geometry_pin_key::vec3_value:  return json::array({0.0, 0.0, 0.0});
        case Geometry_pin_key::vec4_value:  return json::array({0.0, 0.0, 0.0, 0.0});
        case Geometry_pin_key::material:    return json(std::string{});
        default:                            return json{};
    }
}

[[nodiscard]] auto check_pins(const std::vector<Geometry_group_pin>& pins, const char* const direction) -> std::string
{
    if (pins.size() > erhe::graph::max_pin_count) {
        return fmt::format("the group has {} {}s, over the limit of {}", pins.size(), direction, erhe::graph::max_pin_count);
    }
    for (std::size_t i = 0; i < pins.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (is_same_group_pin_name(pins[i].name, pins[j].name)) {
                return fmt::format("the group has two {}s named '{}'", direction, pins[i].name);
            }
        }
    }
    return {};
}

[[nodiscard]] auto pins_json(const std::vector<Geometry_group_pin>& pins) -> json
{
    json array = json::array();
    for (const Geometry_group_pin& pin : pins) {
        array.push_back(json{{"name", pin.name}, {"type", geometry_pin_type_name(pin.key)}});
    }
    return array;
}

[[nodiscard]] auto read_saved_pins(const json& saved, const char* const key, std::vector<Geometry_group_pin>& out_pins) -> bool
{
    out_pins.clear();
    const json::const_iterator pins = saved.find(key);
    if ((pins == saved.end()) || !pins->is_array() || (pins->size() > erhe::graph::max_pin_count)) {
        return false;
    }
    for (const json& entry : *pins) {
        if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string() || !entry.contains("type") || !entry["type"].is_string()) {
            return false;
        }
        const std::optional<std::size_t> pin_key = geometry_group_pin_key_from_type_name(entry["type"].get_ref<const std::string&>());
        if (!pin_key.has_value()) {
            return false;
        }
        out_pins.push_back(Geometry_group_pin{.name = entry["name"].get<std::string>(), .key = pin_key.value()});
    }
    return true;
}

[[nodiscard]] auto same_pins(const std::vector<Geometry_group_pin>& lhs, const std::vector<Geometry_group_pin>& rhs) -> bool
{
    return std::equal(
        lhs.begin(), lhs.end(), rhs.begin(), rhs.end(),
        [](const Geometry_group_pin& a, const Geometry_group_pin& b) { return (a.name == b.name) && (a.key == b.key); }
    );
}

// Whether the group_outputs leave the mesh of the group's shape_output to that node: none gives a mesh or parts, or takes the name.
[[nodiscard]] auto needs_shape_mesh_output(const std::vector<Geometry_group_pin>& outputs) -> bool
{
    return std::ranges::none_of(outputs, [](const Geometry_group_pin& pin) {
        return (pin.key == Geometry_pin_key::geometry) || (pin.key == Geometry_pin_key::part) || is_same_group_pin_name(pin.name, c_shape_mesh_output);
    });
}

} // anonymous namespace

auto Geometry_group_lookup::get_graph_kind() const -> std::string_view
{
    return "geometry graph";
}

auto Geometry_group_lookup::get_group_name_prefix() const -> std::string_view
{
    return "geometry_group_";
}

auto Geometry_group_lookup::refuse_group_name(const std::string_view name) const -> std::string
{
    // The factory resolves an entry before a type, so the entry would replace every node of that type.
    return is_geometry_graph_node_type(name) ? "takes the name of a node type of the geometry graph" : std::string{};
}

auto Geometry_group_lookup::refuse_node_type(const std::string_view type_name) const -> std::string
{
    return is_publishing_geometry_node_type(type_name)
        ? fmt::format("a group holds no '{}' node, which publishes to the Graph Mesh of its graph", type_name)
        : std::string{};
}

auto is_publishing_geometry_node_type(const std::string_view type_name) -> bool
{
    return (type_name == "output") || (type_name == "sdf_raymarch") || (type_name == "sdf_function_output");
}

auto get_geometry_group_lookup() -> const Geometry_group_lookup&
{
    static const Geometry_group_lookup s_lookup{};
    return s_lookup;
}

auto get_geometry_pin_type_names() -> const std::vector<std::string>&
{
    // Index i is Geometry_pin_key value i + 1.
    static const std::vector<std::string> s_names{
        "geometry", "float", "int", "bool", "vec3", "vec4", "mat4", "material", "points", "instances", "sdf", "sdf_function", "part", "profile", "leaf_arc",
        "connector", "handle", "supply", "property", "detail_count", "seed", "check", "light_frame",
        "region", "selection"
    };
    static_assert(Geometry_pin_key::geometry == 1);
    static_assert(Geometry_pin_key::selection == 25);
    return s_names;
}

auto geometry_pin_type_name(const std::size_t key) -> const std::string&
{
    return get_geometry_pin_type_names().at(key - 1);
}

auto get_geometry_group_pin_type_names() -> const std::vector<std::string>&
{
    static const std::vector<std::string> s_names = []() {
        std::vector<std::string> names;
        for (std::size_t i = 0, end = get_geometry_pin_type_names().size(); i < end; ++i) {
            if (is_geometry_group_pin_type(i + 1)) {
                names.push_back(get_geometry_pin_type_names()[i]);
            }
        }
        return names;
    }();
    return s_names;
}

auto is_geometry_group_pin_type(const std::size_t key) -> bool
{
    static_assert(Geometry_pin_key::kit_connector == (Geometry_pin_key::leaf_arc + 1)); // the first that no group has
    return ((key >= Geometry_pin_key::geometry) && (key <= Geometry_pin_key::leaf_arc)) || (key == Geometry_pin_key::region) || (key == Geometry_pin_key::selection);
}

auto geometry_group_pin_key_from_type_name(const std::string_view name) -> std::optional<std::size_t>
{
    const std::vector<std::string>& names = get_geometry_pin_type_names();
    const std::vector<std::string>::const_iterator i = std::find(names.begin(), names.end(), name);
    const std::size_t key = static_cast<std::size_t>(i - names.begin()) + 1;
    return ((i != names.end()) && is_geometry_group_pin_type(key)) ? std::optional<std::size_t>{key} : std::nullopt;
}

auto is_geometry_group_value_type(const std::size_t key) -> bool
{
    return !make_default_value(key).is_null();
}

auto is_geometry_group_value(const std::size_t key, const json& value) -> bool
{
    switch (key) {
        case Geometry_pin_key::float_value: return is_json_number<float>(value);
        case Geometry_pin_key::int_value:   return value.is_number_integer() && is_json_number<int>(value);
        case Geometry_pin_key::bool_value:  return value.is_boolean();
        case Geometry_pin_key::vec3_value:  return is_number_array(value, 3);
        case Geometry_pin_key::vec4_value:  return is_number_array(value, 4);
        case Geometry_pin_key::material:    return value.is_string();
        default:                            return false;
    }
}

auto make_geometry_group_payload(const std::size_t key, const json& value, const Geometry_group_materials& materials) -> Geometry_payload
{
    switch (key) {
        case Geometry_pin_key::float_value: return Geometry_payload{.value = value.get<float>()};
        case Geometry_pin_key::int_value:   return Geometry_payload{.value = value.get<int>()};
        case Geometry_pin_key::bool_value:  return Geometry_payload{.value = value.get<bool>()};
        case Geometry_pin_key::vec3_value:  return Geometry_payload{.value = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()}};
        case Geometry_pin_key::vec4_value: {
            return Geometry_payload{.value = glm::vec4{value[0].get<float>(), value[1].get<float>(), value[2].get<float>(), value[3].get<float>()}};
        }
        case Geometry_pin_key::material: {
            const Geometry_group_materials::const_iterator i = materials.find(value.get_ref<const std::string&>());
            return ((i != materials.end()) && i->second) ? Geometry_payload{.value = i->second} : Geometry_payload{};
        }
        default: return Geometry_payload{};
    }
}

auto read_geometry_group_pin(const json& parameters, const Geometry_group_direction direction, Geometry_group_pin& out_pin) -> std::string
{
    out_pin = Geometry_group_pin{};
    out_pin.name = (direction == Geometry_group_direction::input) ? "in" : "out";
    if (const json::const_iterator name = parameters.find("name"); name != parameters.end()) {
        if (!name->is_string() || name->get_ref<const std::string&>().empty()) {
            return "'name' must be a non-empty string";
        }
        out_pin.name = name->get<std::string>();
    }
    if (const json::const_iterator type = parameters.find("type"); type != parameters.end()) {
        const std::optional<std::size_t> key = type->is_string() ? geometry_group_pin_key_from_type_name(type->get_ref<const std::string&>()) : std::nullopt;
        if (!key.has_value()) {
            return fmt::format("type {} is not one of {}", type->dump(), fmt::join(get_geometry_group_pin_type_names(), ", "));
        }
        out_pin.key = key.value();
    }
    if (const json::const_iterator order = parameters.find("order"); order != parameters.end()) {
        if (!is_geometry_group_value(Geometry_pin_key::int_value, *order)) {
            return "'order' must be an integer";
        }
        out_pin.order = order->get<int>();
    }
    if (direction == Geometry_group_direction::input) {
        out_pin.default_value = make_default_value(out_pin.key);
    }
    if (const json::const_iterator value = parameters.find("default"); value != parameters.end()) {
        if (out_pin.default_value.is_null()) {
            return fmt::format(
                "'default' needs a value-typed input; '{}' is a {} {}",
                out_pin.name, geometry_pin_type_name(out_pin.key), (direction == Geometry_group_direction::input) ? "input" : "output"
            );
        }
        if (!is_geometry_group_value(out_pin.key, *value)) {
            return fmt::format("default {} of '{}' is not a {}", value->dump(), out_pin.name, geometry_pin_type_name(out_pin.key));
        }
        out_pin.default_value = *value;
    }
    if (direction == Geometry_group_direction::input) {
        return read_geometry_group_parameter(parameters, out_pin.name, out_pin.key, out_pin.parameter);
    }
    return {};
}

void write_geometry_group_pin(const Geometry_group_pin& pin, json& out_parameters)
{
    out_parameters["name"]  = pin.name;
    out_parameters["type"]  = geometry_pin_type_name(pin.key);
    out_parameters["order"] = pin.order;
    if (!pin.default_value.is_null()) {
        out_parameters["default"] = pin.default_value;
    }
    write_geometry_group_parameter(pin.parameter, pin.key, out_parameters);
}

void sort_geometry_group_pins(std::vector<Geometry_group_pin>& pins)
{
    std::stable_sort(pins.begin(), pins.end(), [](const Geometry_group_pin& lhs, const Geometry_group_pin& rhs) { return lhs.order < rhs.order; });
}

auto read_geometry_group_interface(const json& asset, Geometry_group_interface& out_interface) -> std::string
{
    out_interface = Geometry_group_interface{};
    const json::const_iterator nodes = asset.find("nodes");
    if ((nodes == asset.end()) || !nodes->is_array()) {
        return "the asset has no 'nodes' array";
    }
    static const json s_no_parameters = json::object();
    bool is_shape = false;
    for (const json& node : *nodes) {
        if (!node.is_object() || !node.contains("type") || !node["type"].is_string()) {
            return "a node of the asset has no type";
        }
        const std::string& type_name = node["type"].get_ref<const std::string&>();
        const bool is_input = (type_name == "group_input");
        if (!is_input && (type_name != "group_output")) {
            is_shape = is_shape || (type_name == c_shape_output_type);
            continue;
        }
        const json& parameters = (node.contains("parameters") && node["parameters"].is_object()) ? node["parameters"] : s_no_parameters;
        Geometry_group_pin pin;
        if (std::string refusal = read_geometry_group_pin(parameters, is_input ? Geometry_group_direction::input : Geometry_group_direction::output, pin); !refusal.empty()) {
            return fmt::format("{}: {}", type_name, refusal);
        }
        (is_input ? out_interface.inputs : out_interface.outputs).push_back(std::move(pin));
    }
    if (is_shape && needs_shape_mesh_output(out_interface.outputs)) {
        // The last one, so the slots of the others stay.
        out_interface.outputs.push_back(Geometry_group_pin{.name = std::string{c_shape_mesh_output}, .key = Geometry_pin_key::geometry, .order = std::numeric_limits<int>::max()});
    }
    if (std::string refusal = check_pins(out_interface.inputs, "input"); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = check_pins(out_interface.outputs, "output"); !refusal.empty()) {
        return refusal;
    }
    sort_geometry_group_pins(out_interface.inputs);
    sort_geometry_group_pins(out_interface.outputs);
    return {};
}

auto geometry_group_interface_json(const Geometry_group_interface& group_pins) -> json
{
    return json{{"inputs", pins_json(group_pins.inputs)}, {"outputs", pins_json(group_pins.outputs)}};
}

auto read_saved_geometry_group_interface(const json& saved, Geometry_group_interface& out_interface) -> bool
{
    return
        saved.is_object() &&
        read_saved_pins(saved, "inputs",  out_interface.inputs) &&
        read_saved_pins(saved, "outputs", out_interface.outputs);
}

auto has_same_pins(const Geometry_group_interface& lhs, const Geometry_group_interface& rhs) -> bool
{
    return same_pins(lhs.inputs, rhs.inputs) && same_pins(lhs.outputs, rhs.outputs);
}

auto is_saved_geometry_group_entry(const json& parameters) -> bool
{
    return parameters.is_object() && parameters.contains("interface") && !parameters.contains("path");
}

void collect_geometry_group_material_names(const json& graph, std::set<std::string>& out_names)
{
    if (!graph.is_object()) {
        return;
    }
    const auto add = [&out_names](const json& name) {
        if (name.is_string() && !name.get_ref<const std::string&>().empty()) {
            out_names.insert(name.get<std::string>());
        }
    };
    if (const json::const_iterator nodes = graph.find("nodes"); (nodes != graph.end()) && nodes->is_array()) {
        for (const json& node : *nodes) {
            if (!node.is_object() || !node.contains("parameters") || !node["parameters"].is_object()) {
                continue;
            }
            const json& parameters = node["parameters"];
            if (const json::const_iterator material = parameters.find("material"); material != parameters.end()) {
                add(*material);
            }
            // Only a material value is a string.
            if (const json::const_iterator values = parameters.find("values"); (values != parameters.end()) && values->is_object()) {
                for (const json& value : *values) {
                    add(value);
                }
            }
            if (node.contains("type") && (node["type"] == "group_input") && parameters.contains("type") && (parameters["type"] == "material") && parameters.contains("default")) {
                add(parameters["default"]);
            }
        }
    }
    if (const json::const_iterator groups = graph.find("groups"); (groups != graph.end()) && groups->is_array()) {
        for (const json& entry : *groups) {
            if (entry.is_object() && entry.contains("asset")) {
                collect_geometry_group_material_names(entry["asset"], out_names); // an asset holds no "groups" of its own
            }
        }
    }
}

} // namespace editor
