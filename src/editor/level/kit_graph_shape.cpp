#include "level/kit_graph_shape.hpp"

#include "editor_log.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/point_at_node.hpp"
#include "geometry_graph/nodes/shape_member_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "graph_editor/embedded_group.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_member.hpp"
#include "level/kit_shapes.hpp"
#include "schematic/schematic_properties.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace editor {

namespace {

using json = nlohmann::json;

// The types doc/plans/level_kit_graph_shapes.md "B1 results" finds safe, the general nodes and the part nodes. None calls
// a callback of a shape: Kit_shape_instances::evaluate() keeps its inputs in a thread_local that a nested call would reuse.
constexpr std::string_view c_node_types[] = {
    "float", "integer", "vector", "components", "bool", "math", "expression", "formulas", "compare", "random", "frame",
    "mesh_measure", "mesh_clearance",
    "switch_float", "switch_int", "switch_vec3", "switch_geometry", "switch_part", "switch_profile", "switch_region", "switch_selection",
    "passthrough", "group_input", "group_output", c_for_each_index_node_type,
    "mesh_box", "mesh_sphere", "mesh_torus", "mesh_cone", "mesh_disc",
    "join", "mesh_boolean", "tag_faces", "bevel_edges", "inset_faces", "delete_faces", "extrude_faces", "set_material", "set_crease", "shell", "mirror", "bend", "twist", "taper", "select_all", "select_tag", "select_normal", "select_slope", "select_sharp", "select_boundary", "select_between", "select_outline", "select_combine", "transform", "distribute", "instance", "repeat", "realize",
    "subdivide", "triangulate", "normalize", "smooth_normals", "reverse",
    "box", "prism", "lathe", "extrusion", "loft", "sweep", "bored_plate", "ring_wall", "faces", "weld", "profile", "formula_profile", "formula_points", c_point_at_node_type, "transform_part", "repeat_part", "part_to_geometry", "geometry_part", "kit_map",
    "region_rectangle", "region_circle", "region_ellipse", "region_slot", "region_polygon", "region_from_profile", "region_boolean", "region_offset", "region_fillet", "region_transform", "region_simplify", "extrude_region",
    "rock_piece", "stone", "rock_shaft", "rock_face", "grid_solid", "loft_lengths", "loft_slope", "hex_lattice", "limit_rise", "trunk", "limb", "foliage_clump", "foliage_tier", "leaf", "leaf_shell", "wind_branch", "leaf_coordinate",
    "stem", "tube", "leaf_arc", "ribbon", "frond", "pointed_leaf",
    c_shape_output_type, c_connector_node_type, c_handle_node_type, c_supply_node_type,
    c_map_property_node_type, c_detail_count_node_type, c_check_node_type, c_light_frame_node_type,
    c_agent_node_type, c_detail_node_type
};

[[nodiscard]] auto refuse_type(const std::string_view type_name, const std::string_view node_name, const std::string_view group_name) -> std::string
{
    const std::string where = group_name.empty() ? std::string{} : fmt::format(" in the group '{}'", group_name);
    if ((type_name == c_group_node_type) || (type_name == c_for_each_part_node_type)) {
        return fmt::format("the node '{}'{} takes a group from a file, where a kit shape holds its groups itself", node_name, where);
    }
    return fmt::format(
        "the node '{}'{} is of type '{}', which a kit shape cannot hold",
        node_name.empty() ? type_name : node_name, where, type_name
    );
}

// The nodes of the asset and of the entries they name. A group file is looked at once it is loaded.
[[nodiscard]] auto refuse_asset(const Embedded_group& group, const std::string_view group_name, std::optional<std::size_t>& out_problem_node_index) -> std::string
{
    const json::const_iterator nodes = group.asset.find("nodes");
    if ((nodes == group.asset.end()) || !nodes->is_array()) {
        return "the asset has no 'nodes' array";
    }
    for (std::size_t i = 0, end = nodes->size(); i < end; ++i) {
        const json& node = (*nodes)[i];
        out_problem_node_index = i;
        const json* const type = (node.is_object() && node.contains("type")) ? &node["type"] : nullptr;
        if ((type == nullptr) || !type->is_string()) {
            return "a node of the asset has no type";
        }
        const std::string&                                                       type_name = type->get_ref<const std::string&>();
        const std::vector<std::shared_ptr<const Embedded_group>>::const_iterator nested    = std::ranges::find(group.groups, type_name, &Embedded_group::name);
        if (nested != group.groups.end()) {
            const std::string          label = get_embedded_group_label(**nested);
            std::optional<std::size_t> inner_index;
            if (std::string refusal = refuse_asset(**nested, label.empty() ? type_name : label, inner_index); !refusal.empty()) {
                return refusal;
            }
        } else if (!is_kit_shape_node_type(type_name)) {
            const json::const_iterator name = node.find("name");
            return refuse_type(type_name, ((name != node.end()) && name->is_string()) ? name->get_ref<const std::string&>() : type_name, group_name);
        }
    }
    out_problem_node_index.reset();
    return {};
}

// The live nodes, those of nested groups and group files included.
[[nodiscard]] auto check_nodes(const Group_node& group, Kit_randomness& out_randomness) -> std::string
{
    std::string refusal;
    visit_geometry_graph_nodes(group.get_subgraph_nodes(), [&](const Geometry_graph_node& node) {
        const std::string&      type_name = node.get_factory_type_name();
        const Group_node* const enclosing = static_cast<const Group_node*>(node.get_enclosing_group());
        const std::string&      label     = enclosing->get_label().empty() ? enclosing->get_path() : enclosing->get_label();
        if (node.makes_draws()) {
            out_randomness = Kit_randomness::seeded;
        }
        if (!refusal.empty()) {
            return;
        }
        if (const Group_node* const nested = dynamic_cast<const Group_node*>(&node); (nested == nullptr) || !nested->is_entry_instance()) {
            refusal = is_kit_shape_node_type(type_name) ? std::string{} : refuse_type(type_name, node.get_name(), (enclosing == &group) ? std::string{} : label);
        }
        if (refusal.empty() && (enclosing != &group) && is_kit_shape_run_node_type(type_name)) {
            refusal = fmt::format("the node '{}' in the group '{}' belongs in the graph of the shape itself; give its value to the group by an input", node.get_name(), label);
        }
        if (refusal.empty() && (type_name == c_for_each_index_node_type) && ((enclosing == &group) || (enclosing->get_run() == Group_run::once))) {
            refusal = fmt::format("the node '{}' belongs in a group that runs for each index", node.get_name());
        }
        for (const erhe::graph::Pin& pin : node.get_input_pins()) {
            if (refusal.empty() && (pin.get_key() == Geometry_pin_key::material)) {
                refusal = fmt::format("the node '{}' takes a material, which a kit shape has by slot", node.get_name());
            }
        }
        for (const erhe::graph::Pin& pin : node.get_output_pins()) {
            if (refusal.empty() && (pin.get_key() == Geometry_pin_key::material)) {
                refusal = fmt::format("the node '{}' gives a material, which a kit shape has by slot", node.get_name());
            }
        }
    });
    return refusal;
}

[[nodiscard]] auto is_given_back(const json& stated, const json& given) -> bool
{
    if (stated.is_object()) {
        for (const auto& [key, value] : stated.items()) {
            if (!given.is_object() || !given.contains(key) || !is_given_back(value, given[key])) {
                return false;
            }
        }
        return given.is_object();
    }
    if (stated.is_array()) {
        return given.is_array() && std::ranges::equal(stated, given, is_given_back);
    }
    if (stated.is_number_float() || given.is_number_float()) { // a file may state 0.1, a node has the float next to it
        return is_json_number<float>(stated) && is_json_number<float>(given) && (stated.get<float>() == given.get<float>());
    }
    return stated == given;
}

// A field no node reads, or that one reads as another value, is a mistake in the file.
[[nodiscard]] auto check_given_back(const Embedded_group& entry, const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes) -> std::string
{
    const json& node_jsons = entry.asset["nodes"];
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        const json stated = node_jsons[i].value("parameters", json::object());
        const auto where  = [&]() { return fmt::format("the node {} ({}) of '{}'", i, nodes[i]->get_name(), get_embedded_group_label(entry)); };
        if (const std::string refusal = nodes[i]->refuse_parameters(stated); !refusal.empty()) {
            return fmt::format("{}: {}", where(), refusal);
        }
        const bool is_interface = dynamic_cast<const Group_interface_node*>(nodes[i].get()) != nullptr;
        json       given        = json::object();
        nodes[i]->write_parameters(given);
        for (const auto& [key, value] : stated.items()) {
            if (!given.contains(key)) {
                if (is_interface && (std::ranges::find(get_geometry_group_parameter_keys(), key) != get_geometry_group_parameter_keys().end())) {
                    continue; // read, and not written where it is the default
                }
                return fmt::format("{} has no field '{}'", where(), key);
            }
            if (!is_given_back(value, given[key])) {
                return fmt::format("{} takes '{}' {} as {}", where(), key, value.dump(), given[key].dump());
            }
        }
        if (const Group_node* const group = dynamic_cast<const Group_node*>(nodes[i].get()); group != nullptr) {
            if (std::string refusal = check_given_back(*group->get_embedded_group(), group->get_subgraph_nodes()); !refusal.empty()) {
                return refusal;
            }
        }
    }
    return {};
}

// The shape_output, what reaches it and every input: an output of the group for other graphs costs a shape nothing. The seed
// links of the inputs are left out: a value derived from the seed is resolved before a run.
[[nodiscard]] auto make_shape_asset(const json& asset, std::vector<std::size_t>& out_node_indices) -> json
{
    const json&           nodes = asset["nodes"];
    const json            links = asset.value("links", json::array());
    std::set<std::size_t> kept;
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        const std::string& type = nodes[i]["type"].get_ref<const std::string&>();
        if (type == c_shape_output_type) {
            kept.insert(i);
        }
    }
    for (std::size_t count = 0; count != kept.size(); ) {
        count = kept.size();
        for (const json& link : links) {
            if (kept.contains(link.value("sink_node", nodes.size()))) {
                kept.insert(link.value("source_node", nodes.size()));
            }
        }
    }
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        if (nodes[i]["type"] == "group_input") {
            kept.insert(i);
        }
    }
    out_node_indices.assign(kept.begin(), kept.end());
    std::map<std::size_t, std::size_t> new_indices;
    json result = asset;
    result["nodes"] = json::array();
    result["links"] = json::array();
    for (const std::size_t index : kept) {
        new_indices[index] = result["nodes"].size();
        result["nodes"].push_back(nodes[index]);
    }
    for (const json& link : links) {
        const std::size_t source = link.value("source_node", nodes.size());
        const std::size_t sink   = link.value("sink_node",   nodes.size());
        if (kept.contains(source) && kept.contains(sink) && (nodes[sink]["type"] != "group_input")) {
            json& new_link = result["links"].emplace_back(link);
            new_link["source_node"] = new_indices[source];
            new_link["sink_node"]   = new_indices[sink];
        }
    }
    return result;
}

[[nodiscard]] auto make_parameter(const Geometry_group_pin& pin, Kit_parameter& out) -> std::string
{
    const Geometry_group_parameter& stated  = pin.parameter;
    const bool                      is_enum = !stated.labels.empty();
    if ((pin.key != Geometry_pin_key::float_value) && (pin.key != Geometry_pin_key::int_value)) {
        return fmt::format("the input '{}' is a {}; a parameter is a float or an int", pin.name, geometry_pin_type_name(pin.key));
    }
    if (!is_enum && !stated.range.has_value()) {
        return fmt::format("the input '{}' has no range", pin.name);
    }
    const Geometry_group_parameter::Range range = is_enum ? Geometry_group_parameter::Range{0.0, static_cast<double>(stated.labels.size() - 1)} : stated.range.value();
    out = Kit_parameter{.name = pin.name, .description = stated.description, .unit = stated.unit, .default_scale = stated.default_scale};
    const Geometry_group_parameter::Range derive_range = (stated.derive.has_value() && stated.derive->range.has_value()) ? stated.derive->range.value() : range;
    if (pin.key == Geometry_pin_key::float_value) {
        out.type          = Kit_parameter_type::float_value;
        out.float_default = pin.default_value.get<float>();
        out.float_min     = static_cast<float>(range.min_value);
        out.float_max     = static_cast<float>(range.max_value);
    } else {
        out.type        = is_enum ? Kit_parameter_type::enum_value : Kit_parameter_type::int_value;
        out.int_default = pin.default_value.get<int>();
        out.int_min     = static_cast<int>(range.min_value);
        out.int_max     = static_cast<int>(range.max_value);
        out.enum_values = stated.labels;
    }
    if (stated.derive.has_value()) {
        out.derive         = Kit_derive::derivable;
        out.default_source = stated.derive->default_source;
        if (pin.key == Geometry_pin_key::float_value) {
            out.derive_float_min  = static_cast<float>(derive_range.min_value);
            out.derive_float_max  = static_cast<float>(derive_range.max_value);
            out.derive_float_step = static_cast<float>(stated.derive->step);
        } else {
            out.derive_int_min = static_cast<int>(derive_range.min_value);
            out.derive_int_max = static_cast<int>(derive_range.max_value);
        }
    }
    out.text_presence = stated.text_presence;
    return {};
}

[[nodiscard]] auto find_input_node(const json& nodes, const std::string_view name) -> std::optional<std::size_t>
{
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        if ((nodes[i]["type"] == "group_input") && (nodes[i].value("parameters", json::object()).value("name", std::string{}) == name)) {
            return i;
        }
    }
    return {};
}

// What the members of the shape state.
class Shape_members
{
public:
    std::vector<Kit_connector_fields> connectors;
    std::vector<Kit_handle_fields>    handles;
    std::vector<Kit_supply_fields>    supplies;
    std::vector<Kit_property_mapping> property_mappings;
    std::vector<Kit_detail_count>     detail_counts;
    std::vector<Kit_check_fields>     checks;
    std::vector<Kit_light_frame_fields> light_frames;
};

[[nodiscard]] auto refuse_references(const Kit_shape_definition& shape, const Shape_members& members) -> std::string
{
    const auto is_of_type = [&shape](const std::string_view name, const Kit_parameter_type type) {
        const std::optional<std::size_t> index = shape.find_parameter(name);
        return index.has_value() && (shape.parameters[index.value()].type == type);
    };
    if (!is_of_type("seed", Kit_parameter_type::int_value)) {
        return "it has no int input 'seed', which every shape has";
    }
    for (const char* const name : {c_kit_shading_parameter, c_kit_detail_parameter}) {
        if (shape.find_parameter(name).has_value()) {
            return fmt::format("the input '{}' has the name of one that every shape gets", name);
        }
    }
    for (const Kit_detail_count& count : members.detail_counts) {
        if (!is_of_type(count.parameter, Kit_parameter_type::int_value)) {
            return fmt::format("the detail count '{}' is no int input", count.parameter);
        }
    }
    for (std::size_t i = 0, end = members.property_mappings.size(); i < end; ++i) {
        const Kit_property_mapping& mapping = members.property_mappings[i];
        const bool is_known = (get_kind(mapping.property) == Kit_property_kind::length)
            ? is_of_type(mapping.target, Kit_parameter_type::float_value)
            : (std::ranges::find(shape.material_slots, mapping.target) != shape.material_slots.end());
        if (!is_known) {
            return fmt::format("the property '{}' maps onto '{}', which the shape has not", c_str(mapping.property), mapping.target);
        }
    }
    return {};
}

// The fields of the members, with what their links name. The mappings are by property and the counts by parameter, as the
// order of their links says nothing.
[[nodiscard]] auto read_members(
    const Kit_shape_definition& shape,
    const Shape_member_nodes&   nodes,
    Shape_members&              out,
    const erhe::graph::Node*&   out_problem_node
) -> std::string
{
    const auto refuse = [&out_problem_node](const erhe::graph::Node* const node, const std::string_view type_name, const std::string_view cause) {
        out_problem_node = node;
        return fmt::format("{}: {}", type_name, cause);
    };
    for (const Connector_node* const node : nodes.connectors) {
        out.connectors.push_back(node->get_fields());
    }
    for (const Handle_node* const node : nodes.handles) {
        if (const std::string refusal = node->make_fields(out.handles.emplace_back()); !refusal.empty()) {
            return refuse(node, c_handle_node_type, refusal);
        }
    }
    for (const Supply_node* const node : nodes.supplies) {
        if (const std::string refusal = node->make_fields(out.supplies.emplace_back()); !refusal.empty()) {
            return refuse(node, c_supply_node_type, refusal);
        }
    }
    for (std::size_t i = 0, end = nodes.property_mappings.size(); i < end; ++i) {
        const Map_property_node* const node = nodes.property_mappings[i];
        Kit_property_mapping           mapping;
        if (const std::string refusal = node->make_mapping(mapping); !refusal.empty()) {
            return refuse(node, c_map_property_node_type, refusal);
        }
        if (const std::size_t same = static_cast<std::size_t>(std::ranges::find(out.property_mappings, mapping) - out.property_mappings.begin()); same < i) {
            return refuse(node, c_map_property_node_type, fmt::format(
                "the nodes '{}' and '{}' both map '{}' onto '{}'", nodes.property_mappings[same]->get_name(), node->get_name(), c_str(mapping.property), mapping.target
            ));
        }
        out.property_mappings.push_back(std::move(mapping));
    }
    for (std::size_t i = 0, end = nodes.detail_counts.size(); i < end; ++i) {
        const Detail_count_node* const node = nodes.detail_counts[i];
        Kit_detail_count               count;
        if (const std::string refusal = node->make_detail_count(count); !refusal.empty()) {
            return refuse(node, c_detail_count_node_type, refusal);
        }
        const std::size_t same = static_cast<std::size_t>(std::ranges::find(out.detail_counts, count.parameter, &Kit_detail_count::parameter) - out.detail_counts.begin());
        if (same < i) {
            return refuse(node, c_detail_count_node_type, fmt::format(
                "the nodes '{}' and '{}' both scale the input '{}'", nodes.detail_counts[same]->get_name(), node->get_name(), count.parameter
            ));
        }
        out.detail_counts.push_back(std::move(count));
    }
    for (const Check_node* const node : nodes.checks) {
        out.checks.push_back(node->get_fields());
    }
    for (const Light_frame_node* const node : nodes.light_frames) {
        out.light_frames.push_back(node->get_fields());
    }
    std::ranges::sort(out.property_mappings, {}, [](const Kit_property_mapping& mapping) { return std::tie(mapping.property, mapping.target); });
    std::ranges::sort(out.detail_counts,     {}, [&shape](const Kit_detail_count& count) { return shape.find_parameter(count.parameter); });
    return {};
}

// An input with a seed range takes its value from the seed, and has the link that says so.
[[nodiscard]] auto check_seed_links(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, std::optional<std::size_t>& out_problem_node_index) -> std::string
{
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        const Group_input_node* const input = dynamic_cast<const Group_input_node*>(nodes[i].get());
        if ((input == nullptr) || !input->get_group_pin().parameter.derive.has_value()) {
            continue;
        }
        std::string name;
        std::string refusal = get_linked_parameter(*input, 0, name);
        if (refusal.empty() && (name != "seed")) {
            refusal = fmt::format("its pin 'seed' is linked to the input '{}' and not to 'seed'", name);
        }
        if (!refusal.empty()) {
            out_problem_node_index = i;
            return fmt::format("the input '{}' can take its value from the seed: {}", input->get_group_pin().name, refusal);
        }
    }
    return {};
}

// The agent is no parameter of a piece, so it reaches the messages about walking alone.
[[nodiscard]] auto check_agent_use(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, const erhe::graph::Node*& out_problem_node) -> std::string
{
    std::vector<const erhe::graph::Node*> reached;
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (node->get_factory_type_name() == c_agent_node_type) {
            reached.push_back(node.get());
        }
    }
    for (std::size_t i = 0; i < reached.size(); ++i) {
        for (const erhe::graph::Pin& pin : reached[i]->get_output_pins()) {
            for (const erhe::graph::Link* const link : pin.get_links()) {
                const erhe::graph::Node* const sink  = link->get_sink()->get_owner_node();
                const Check_node* const        check = dynamic_cast<const Check_node*>(sink);
                const bool is_product =
                    (dynamic_cast<const Shape_output_node*>(sink) != nullptr) && (link->get_sink()->get_slot() != Shape_output_node::c_checks_slot);
                if (is_product || ((check != nullptr) && (check->get_fields().kind != Kit_check_kind::walkability))) {
                    out_problem_node = is_product ? reached[i] : sink;
                    return fmt::format("the agent reaches '{}', and only a check of kind walkability may depend on it", sink->get_name());
                }
                if (std::ranges::find(reached, sink) == reached.end()) {
                    reached.push_back(sink);
                }
            }
        }
    }
    return {};
}

[[nodiscard]] auto take_members(const Shape_members& members, Kit_shape_definition& io_shape) -> std::string
{
    for (const std::string& refusal : {
        check_kit_connector_fields(members.connectors),
        check_kit_handle_fields   (io_shape, members.handles),
        check_kit_supply_fields   (io_shape, members.supplies),
        check_kit_check_fields    (members.checks),
        check_kit_light_frame_fields(members.light_frames)
    }) {
        if (!refusal.empty()) {
            return refusal;
        }
    }
    for (const Kit_connector_fields& fields : members.connectors) {
        io_shape.connector_declarations.push_back(Kit_connector_declaration{.name = fields.name, .types = fields.types});
    }
    for (const Kit_handle_fields& fields : members.handles) {
        io_shape.handles.push_back(fields.handle);
    }
    io_shape.property_mappings = members.property_mappings;
    io_shape.detail_counts     = members.detail_counts;
    return {};
}

void take_fields(const Kit_shape_fields& fields, Kit_shape_definition& out)
{
    out.id                      = fields.id;
    out.kit                     = fields.kit;
    out.display_name            = fields.display_name;
    out.description             = fields.description;
    out.tags                    = fields.tags;
    out.material_slots          = fields.material_slots;
    out.normal_style            = fields.normal_style;
    out.hard_edge_angle_degrees = fields.hard_edge_angle_degrees;
    out.default_shading         = fields.default_shading;
    out.collision               = fields.collision;
    out.mesh_kind               = fields.mesh_kind;
    out.origin_rule             = fields.origin_rule;
    out.mirror_planes           = fields.mirror_planes;
    out.foliage_radius          = fields.foliage_radius;
    out.wind                    = fields.wind;
}

[[nodiscard]] auto evaluate_scaled(Kit_shape_instances_holder& instances, const Kit_parameter_values& values) -> std::shared_ptr<const Kit_shape_products>
{
    return values.get_shape()->detail_counts.empty() ? instances.evaluate(values) : instances.evaluate(get_kit_detail_values(values));
}

// Each evaluates the values, or takes what another callback had them evaluated for.
void set_callbacks(const std::shared_ptr<Kit_shape_instances_holder>& instances, const Shape_members& members, Kit_shape_definition& out)
{
    const Shape_output_node& output    = instances->get_instances()->get_shape_output();
    const auto               is_linked = [&output](const std::size_t slot) { return !output.get_input_pins()[slot].get_links().empty(); };
    out.get_mesh_revision = [instances]() { return instances->get_mesh_revision(); };
    // At the values the detail scales, as finish_kit_shape_definition() has the callbacks of the mesh: one run for all.
    out.check_combination = [instances](const Kit_parameter_values& values) -> std::string {
        const std::shared_ptr<const Kit_shape_products> products = evaluate_scaled(*instances, values);
        const std::string&                              problem  = products->combination_failure.empty() ? products->error : products->combination_failure;
        return problem.empty() ? std::string{} : fmt::format("{}: {}", values.get_shape()->id, problem);
    };
    if (std::ranges::find(members.checks, Kit_check_kind::walkability, &Kit_check_fields::kind) != members.checks.end()) {
        out.check_walkability = [instances](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            const std::shared_ptr<const Kit_shape_products> products = instances->evaluate(values, agent);
            return products->walkability_failure.empty() ? std::string{} : fmt::format("{}: {}", values.get_shape()->id, products->walkability_failure);
        };
    }
    if (!members.light_frames.empty()) {
        out.get_light_frames = [instances](const Kit_parameter_values& values, std::vector<Kit_light_frame>& out_frames) {
            const std::shared_ptr<const Kit_shape_products> products = instances->evaluate(values);
            if (products->error.empty()) {
                out_frames.assign(products->light_frames.begin(), products->light_frames.end());
            } else {
                out_frames.clear();
            }
        };
    }
    // The list is immutable and shared: it runs here, on a builder of the call, after the instance is free again.
    out.generator = [instances](const Kit_parameter_values& values, GEO::Mesh& mesh) {
        const std::shared_ptr<const Kit_shape_products> products = instances->evaluate(values);
        if (!products->error.empty()) {
            log_scene->error("Kit shape '{}' has no mesh: {}", values.get_shape()->id, products->error);
            return;
        }
        Kit_mesh_builder builder{get_kit_crease_degrees(values)};
        run_kit_part_list(*products->mesh, builder);
        builder.write(mesh);
    };
    if (is_linked(Shape_output_node::c_collision_slot)) {
        out.get_collision = [instances](const Kit_parameter_values& values) { return instances->evaluate(values)->collision; };
    }
    if (is_linked(Shape_output_node::c_ceiling_scale_slot) || (output.get_fields().ceiling_scale != 1.0f)) {
        out.get_ceiling_scale = [instances](const Kit_parameter_values& values) { return evaluate_scaled(*instances, values)->ceiling_scale; };
    }
    if (!members.connectors.empty()) {
        out.get_connectors = [instances](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            const std::shared_ptr<const Kit_shape_products> products = instances->evaluate(values);
            if (products->error.empty()) {
                out_connectors.assign(products->connectors.begin(), products->connectors.end());
            } else {
                out_connectors.clear();
            }
        };
    }
    if (!members.supplies.empty()) {
        out.get_supply = [instances](const Kit_piece_view& piece, const std::string_view connector_name, Kit_supply_list& out_supply) {
            out_supply.clear();
            const std::shared_ptr<const Kit_shape_products> products = evaluate_scaled(*instances, *piece.values);
            for (const Kit_shape_supply& supply : products->supply) {
                if (!products->error.empty() || (connector_name != supply.connector)) {
                    continue;
                }
                if (!supply.slot.has_value()) {
                    out_supply.add(Kit_supplied_value{.property = supply.property, .priority = supply.priority, .length = supply.length});
                } else if (supply.slot.value() < piece.slot_materials.size()) {
                    out_supply.add(Kit_supplied_value{.property = supply.property, .priority = supply.priority, .material = piece.slot_materials[supply.slot.value()]});
                }
            }
        };
    }
    bool has_seam_sides = std::ranges::find(output.get_fields().seam_sides, true) != output.get_fields().seam_sides.end();
    for (std::size_t i = 0; i < c_kit_side_count; ++i) {
        has_seam_sides = has_seam_sides || is_linked(Shape_output_node::c_first_side_slot + i);
    }
    if (has_seam_sides) {
        out.get_seam_sides = [instances](const Kit_parameter_values& values) { return instances->evaluate(values)->seam_sides; };
    }
}

[[nodiscard]] auto make_definition(
    App_context&                                 context,
    const std::shared_ptr<const Embedded_group>& group,
    const std::size_t                            instance_count,
    Kit_graph_shape&                             out_shape,
    std::string&                                 out_id,
    std::optional<std::size_t>&                  out_problem_node_index
) -> std::string
{
    if (std::string refusal = refuse_asset(*group, {}, out_problem_node_index); !refusal.empty()) {
        return refusal;
    }
    const json&                nodes = group->asset["nodes"];
    const json                 output_type(c_shape_output_type);
    std::optional<std::size_t> output_index;
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        if (nodes[i]["type"] != output_type) {
            continue;
        }
        if (output_index.has_value()) {
            out_problem_node_index = i;
            return fmt::format("it has more than one '{}' node", c_shape_output_type);
        }
        output_index = i;
    }
    if (!output_index.has_value()) {
        return fmt::format("it has no '{}' node", c_shape_output_type);
    }
    out_problem_node_index = output_index; // for each refusal that is of no other node
    Kit_shape_fields fields;
    if (std::string refusal = read_kit_shape_fields(nodes[output_index.value()].value("parameters", json::object()), fields); !refusal.empty()) {
        return refusal;
    }
    out_id = fields.id;
    if (std::string refusal = check_kit_shape_fields(fields); !refusal.empty()) {
        return refusal;
    }

    Kit_shape_definition     shape;
    Geometry_group_interface pins;
    take_fields(fields, shape);
    if (std::string refusal = read_geometry_group_interface(group->asset, pins); !refusal.empty()) {
        return refusal; // more inputs than a node has pins, too
    }
    for (const Geometry_group_pin& pin : pins.inputs) {
        if (std::string refusal = make_parameter(pin, shape.parameters.emplace_back()); !refusal.empty()) {
            out_problem_node_index = find_input_node(nodes, pin.name);
            return refusal;
        }
    }

    // The whole group loads, not only what the shape needs of it.
    Group_node probe{context};
    probe.set_embedded_group(group);
    for (const std::string* const refusal : {&probe.get_definition_error(), &probe.get_nested_error()}) {
        if (!refusal->empty()) {
            return *refusal;
        }
    }
    if (std::string refusal = check_nodes(probe, shape.randomness); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = check_given_back(*group, probe.get_subgraph_nodes()); !refusal.empty()) {
        return refusal;
    }
    Shape_members members;
    const std::vector<std::shared_ptr<Geometry_graph_node>>& live_nodes = probe.get_subgraph_nodes();
    if (std::string refusal = check_seed_links(live_nodes, out_problem_node_index); !refusal.empty()) {
        return refusal;
    }
    const Shape_output_node& shape_output = static_cast<const Shape_output_node&>(*live_nodes[output_index.value()]);
    Shape_member_nodes       member_nodes;
    const erhe::graph::Node* problem_node   = nullptr;
    std::string              member_refusal = find_shape_members(shape_output, member_nodes, problem_node);
    if (member_refusal.empty()) {
        member_refusal = read_members(shape, member_nodes, members, problem_node);
    }
    if (member_refusal.empty()) {
        member_refusal = check_agent_use(live_nodes, problem_node);
    }
    if (!member_refusal.empty()) {
        const auto get_node = [](const std::shared_ptr<Geometry_graph_node>& node) { return static_cast<const erhe::graph::Node*>(node.get()); };
        out_problem_node_index = static_cast<std::size_t>(std::ranges::find(live_nodes, problem_node, get_node) - live_nodes.begin());
        return member_refusal;
    }
    if (std::string refusal = refuse_references(shape, members); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = take_members(members, shape); !refusal.empty()) {
        return refusal;
    }

    const std::shared_ptr<Embedded_group> shape_group = std::make_shared<Embedded_group>(*group);
    std::vector<std::size_t> node_indices;
    shape_group->asset = make_shape_asset(group->asset, node_indices);
    std::string                                refusal;
    const std::shared_ptr<Kit_shape_instances> pool = std::make_shared<Kit_shape_instances>(context, shape_group, std::move(node_indices), instance_count, refusal);
    if (!refusal.empty()) {
        return refusal;
    }
    const std::shared_ptr<Kit_shape_instances_holder> instances = std::make_shared<Kit_shape_instances_holder>(pool);
    set_callbacks(instances, members, shape);
    if (pool->reads_detail()) {
        shape.detail_response = Kit_detail_response::scaled;
    }
    finish_kit_shape_definition(shape);
    if (shape.parameters.size() > c_schematic_piece_pin_limit) {
        return fmt::format("it has {} parameters with '{}' and '{}', over the limit of {}", shape.parameters.size(), c_kit_shading_parameter, c_kit_detail_parameter, c_schematic_piece_pin_limit);
    }

    const Kit_lengths          lengths;
    const Kit_parameter_values values = make_default_values(shape, lengths.module, lengths.wall_height);
    refusal = values.validate(); // asks check_combination too
    if (!refusal.empty()) {
        if (const std::shared_ptr<const Kit_shape_products> products = evaluate_scaled(*instances, values); products->problem_node_index.has_value()) {
            out_problem_node_index = products->problem_node_index;
        }
        return fmt::format("its default values give no shape: {}", refusal);
    }
    GEO::Mesh mesh{3, true};
    shape.generator(values, mesh);
    shape.triangle_budget = count_kit_triangles(mesh);
    const float        ceiling_scale = shape.get_ceiling_scale ? std::max(shape.get_ceiling_scale(values), 1.0f) : 1.0f;
    const unsigned int ceiling       = static_cast<unsigned int>(static_cast<float>(c_kit_triangle_ceiling) * ceiling_scale);
    if (shape.triangle_budget > ceiling) {
        return fmt::format("its default values make {} triangles; a shape takes at most {}", shape.triangle_budget, ceiling);
    }
    out_shape = Kit_graph_shape{.definition = std::move(shape), .instances = instances};
    return {};
}

} // anonymous namespace

auto is_kit_shape_node_type(const std::string_view type_name) -> bool
{
    return
        (type_name.starts_with("conway") && is_geometry_graph_node_type(type_name)) ||
        (std::ranges::find(c_node_types, type_name) != std::ranges::end(c_node_types));
}

auto make_kit_shape_input_defaults(const std::span<const Geometry_group_pin> inputs, const Kit_lengths& lengths) -> std::map<std::string, json>
{
    Kit_shape_definition shape;
    for (const Geometry_group_pin& pin : inputs) {
        if (Kit_parameter parameter; make_parameter(pin, parameter).empty()) {
            shape.parameters.push_back(std::move(parameter));
        }
    }
    const Kit_parameter_values  values = make_default_values(shape, lengths.module, lengths.wall_height);
    std::map<std::string, json> defaults;
    for (std::size_t i = 0, end = shape.parameters.size(); i < end; ++i) {
        const Kit_parameter_value& value = values.get_values()[i];
        defaults.emplace(shape.parameters[i].name, (shape.parameters[i].type == Kit_parameter_type::float_value) ? json(value.float_value) : json(value.int_value));
    }
    return defaults;
}

auto find_kit_shape_output_node(const Embedded_group& group) -> std::optional<std::size_t>
{
    const json& nodes = group.asset["nodes"];
    const json  output_type(c_shape_output_type);
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        if (nodes[i]["type"] == output_type) {
            return i;
        }
    }
    return {};
}

auto make_kit_shape_definition(
    App_context&                                 context,
    const std::shared_ptr<const Embedded_group>& group,
    const std::size_t                            instance_count,
    Kit_graph_shape&                             out_shape,
    std::optional<std::size_t>* const            out_problem_node_index
) -> std::string
{
    std::string                id;
    std::string                refusal;
    std::optional<std::size_t> problem_node_index;
    try {
        refusal = make_definition(context, group, instance_count, out_shape, id, problem_node_index);
    } catch (const json::exception& exception) {
        refusal = fmt::format("the asset is malformed: {}", exception.what());
    }
    if ((out_problem_node_index != nullptr) && !refusal.empty()) {
        *out_problem_node_index = problem_node_index;
    }
    return refusal.empty() ? std::string{} : fmt::format("kit shape '{}': {}", id.empty() ? group->name : id, refusal);
}

} // namespace editor
