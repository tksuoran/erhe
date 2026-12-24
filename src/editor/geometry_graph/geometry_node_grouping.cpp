#include "geometry_graph/geometry_node_grouping.hpp"

#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_group_file.hpp"
#include "geometry_graph/geometry_payload.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "geometry_graph/nodes/formula_profile_node.hpp"
#include "geometry_graph/nodes/formulas_node.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "graph_editor/graph_serialization.hpp"
#include "graph_editor/group_boundary.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_primitive/material.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace editor {

namespace {

using json = nlohmann::json;

constexpr float c_column_width      = 320.0f;
constexpr float c_row_height        = 200.0f;
constexpr float c_interface_spacing = 140.0f; // from one interface node to the next
constexpr float c_preview_spacing   = 320.0f; // from one with a preview
constexpr float c_column_gap        = 60.0f;

[[nodiscard]] auto as_group(const std::shared_ptr<Geometry_graph_node>& node) -> std::shared_ptr<Group_node>
{
    return std::dynamic_pointer_cast<Group_node>(node);
}

[[nodiscard]] auto get_shared(const erhe::graph::Pin& pin) -> std::shared_ptr<Geometry_graph_node>
{
    return std::dynamic_pointer_cast<Geometry_graph_node>(pin.get_owner_node()->node_from_this());
}

class Bounds
{
public:
    void add(const ImVec2& position)
    {
        min = is_empty ? position : ImVec2{std::min(min.x, position.x), std::min(min.y, position.y)};
        max = is_empty ? position : ImVec2{std::max(max.x, position.x), std::max(max.y, position.y)};
        is_empty = false;
    }
    [[nodiscard]] auto get_middle() const -> ImVec2 { return ImVec2{0.5f * (min.x + max.x), 0.5f * (min.y + max.y)}; }

    ImVec2 min{0.0f, 0.0f};
    ImVec2 max{0.0f, 0.0f};
    bool   is_empty{true};
};

// Why the content of a group node cannot be taken as it is; empty: it can.
[[nodiscard]] auto refuse_group_content(const Group_node& group) -> std::string
{
    if (!group.get_definition_error().empty()) {
        return group.get_definition_error();
    }
    if (!group.is_loaded()) {
        return "it has no group file or entry loaded";
    }
    if (!group.get_outdated_reason().empty()) {
        return fmt::format("it is outdated: {}", group.get_outdated_reason());
    }
    return group.get_nested_error().empty() ? std::string{} : fmt::format("a group in it has an error: {}", group.get_nested_error());
}

constexpr const char* c_unsaved_edits_refusal = "the group, or one in it, holds edits that are not saved; enter it and save or discard them first";

// What the payload is as a value of that pin type; unset for one that is not evaluated.
[[nodiscard]] auto get_payload_value(const std::size_t key, const Geometry_payload& payload) -> std::optional<json>
{
    const auto to_array = [](const float* const values, const std::size_t count) -> std::optional<json> {
        const bool is_finite = std::all_of(values, values + count, [](const float value) { return std::isfinite(value); }); // JSON has no text for the others
        return is_finite ? std::optional<json>{json(std::vector<float>(values, values + count))} : std::nullopt;
    };
    switch (key) {
        case Geometry_pin_key::float_value: {
            const float* const value = std::get_if<float>(&payload.value);
            return ((value != nullptr) && std::isfinite(*value)) ? std::optional<json>{*value} : std::nullopt;
        }
        case Geometry_pin_key::int_value: {
            const int* const value = std::get_if<int>(&payload.value);
            return (value != nullptr) ? std::optional<json>{*value} : std::nullopt;
        }
        case Geometry_pin_key::bool_value: {
            const bool* const value = std::get_if<bool>(&payload.value);
            return (value != nullptr) ? std::optional<json>{*value} : std::nullopt;
        }
        case Geometry_pin_key::vec3_value: {
            const glm::vec3* const value = std::get_if<glm::vec3>(&payload.value);
            return (value != nullptr) ? to_array(&value->x, 3) : std::nullopt;
        }
        case Geometry_pin_key::vec4_value: {
            const glm::vec4* const value = std::get_if<glm::vec4>(&payload.value);
            return (value != nullptr) ? to_array(&value->x, 4) : std::nullopt;
        }
        case Geometry_pin_key::material: {
            const std::shared_ptr<erhe::primitive::Material> material = payload.get_material();
            return material ? std::optional<json>{material->get_name()} : std::nullopt;
        }
        default: return {};
    }
}

// What an unlinked input pin of the node takes, where a parameter has the name of the pin.
[[nodiscard]] auto get_parameter_value(const Geometry_graph_node& node, const std::size_t slot) -> std::optional<json>
{
    if (const Group_node* const group = dynamic_cast<const Group_node*>(&node); group != nullptr) {
        const Geometry_group_pin& pin   = group->get_group_pins().inputs.at(slot);
        const json&               value = group->get_input_value(pin);
        return is_geometry_group_value(pin.key, value) ? std::optional<json>{value} : std::nullopt;
    }
    if (const Formulas_node* const formulas = dynamic_cast<const Formulas_node*>(&node); formulas != nullptr) {
        return formulas->get_input_value(slot);
    }
    if (const Formula_profile_node* const profile = dynamic_cast<const Formula_profile_node*>(&node); profile != nullptr) {
        const json value = profile->get_input_value(slot);
        return value.is_null() ? std::nullopt : std::optional<json>{value};
    }
    const erhe::graph::Pin& pin        = node.get_input_pins().at(slot);
    json                    parameters = json::object();
    node.write_parameters(parameters);
    for (json::const_iterator i = parameters.cbegin(), end = parameters.cend(); i != end; ++i) {
        if (is_same_group_pin_name(i.key(), pin.get_name()) && is_geometry_group_value(pin.get_key(), i.value())) {
            return i.value();
        }
    }
    return {};
}

[[nodiscard]] auto make_link(erhe::graph::Pin& source, erhe::graph::Pin& sink, Graph_link_routing&& routing) -> Geometry_graph_link_record
{
    Geometry_graph_link_record record = make_graph_link_record<Geometry_graph_node>(&source, &sink);
    record.routing = std::move(routing);
    return record;
}

[[nodiscard]] auto make_interface_node_json(
    const Geometry_group_direction direction,
    const Group_interface_pin&     pin,
    const std::size_t              order,
    const std::optional<ImVec2>&   position,
    const std::optional<json>&     default_value
) -> json
{
    json parameters{{"name", pin.name}, {"type", geometry_pin_type_name(pin.key)}, {"order", order}};
    if (default_value.has_value()) {
        parameters["default"] = default_value.value();
    }
    Geometry_group_pin group_pin;
    static_cast<void>(read_geometry_group_pin(parameters, direction, group_pin)); // it adds the default of the type
    write_geometry_group_pin(group_pin, parameters);
    json node_json{{"type", (direction == Geometry_group_direction::input) ? "group_input" : "group_output"}, {"parameters", std::move(parameters)}};
    if (position.has_value()) {
        node_json["x"] = position->x;
        node_json["y"] = position->y;
    }
    return node_json;
}

} // anonymous namespace

auto make_unique_group_label(const std::string& label, const Embedded_group_table& table) -> std::string
{
    const std::size_t last = label.find_last_not_of("0123456789");
    const std::string base = ((last != std::string::npos) && (last > 0) && (last + 1 < label.size()) && (label[last] == ' ')) ? label.substr(0, last) : label;
    for (std::size_t number = 2; ; ++number) {
        const std::string candidate = fmt::format("{} {}", base, number);
        if ((candidate != label) && std::ranges::none_of(table.get_entries(), [&candidate](const std::shared_ptr<const Embedded_group>& entry) {
            return get_embedded_group_label(*entry) == candidate;
        })) {
            return candidate;
        }
    }
}

auto plan_group_selected(
    App_context&                                             context,
    const Geometry_grouping_level&                           level,
    const std::vector<std::shared_ptr<Geometry_graph_node>>& selected,
    const std::string&                                       label,
    Geometry_node_replacement&                               out_replacement
) -> std::string
{
    out_replacement = Geometry_node_replacement{};
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes  = level.nodes;
    const Geometry_group_lookup&                             lookup = get_geometry_group_lookup();

    // The level as plain data.
    std::map<const erhe::graph::Node*, std::size_t> node_index;
    std::vector<Group_boundary_node>                boundary_nodes;
    std::vector<Group_boundary_link>                boundary_links;
    std::vector<const erhe::graph::Link*>           links; // parallel to boundary_links
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        node_index.emplace(node.get(), boundary_nodes.size());
        const ImVec2        position = level.find_place(*node).value_or(Geometry_grouping_level::Place{}).position;
        Group_boundary_node boundary_node{
            .id        = node->get_id(),
            .name      = node->get_name(),
            .x         = position.x,
            .y         = position.y,
            .inputs    = {},
            .outputs   = {},
            .refusal   = lookup.refuse_node_type(node->get_factory_type_name()),
            .kind      = ((dynamic_cast<const Group_interface_node*>(node.get()) != nullptr) || (node->get_factory_type_name() == c_for_each_index_node_type)) ? Group_boundary_node_kind::interface_node : Group_boundary_node_kind::ordinary,
            .selection = (std::ranges::find(selected, node) != selected.end()) ? Group_boundary_selection::selected : Group_boundary_selection::outside
        };
        if (const std::shared_ptr<Group_node> group = as_group(node); group) {
            boundary_node.refusal = group->holds_unsaved_edits() ? std::string{c_unsaved_edits_refusal} : refuse_group_content(*group);
        }
        for (const erhe::graph::Pin& pin : node->get_input_pins()) {
            boundary_node.inputs.push_back(Group_boundary_pin{.name = std::string{pin.get_name()}, .key = pin.get_key()});
        }
        for (const erhe::graph::Pin& pin : node->get_output_pins()) {
            boundary_node.outputs.push_back(Group_boundary_pin{.name = std::string{pin.get_name()}, .key = pin.get_key()});
        }
        boundary_nodes.push_back(std::move(boundary_node));
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        for (const erhe::graph::Pin& pin : node->get_input_pins()) {
            for (const erhe::graph::Link* const link : pin.get_links()) {
                boundary_links.push_back(Group_boundary_link{
                    .source_node = node_index.at(link->get_source()->get_owner_node()),
                    .source_slot = link->get_source()->get_slot(),
                    .sink_node   = node_index.at(node.get()),
                    .sink_slot   = pin.get_slot()
                });
                links.push_back(link);
            }
        }
    }
    Group_boundary boundary;
    if (std::string refusal = find_group_boundary(boundary_nodes, boundary_links, erhe::graph::max_pin_count, boundary); !refusal.empty()) {
        return refusal;
    }
    for (const std::vector<Group_interface_pin>* const pins : {&boundary.inputs, &boundary.outputs}) {
        for (const Group_interface_pin& pin : *pins) {
            if (!is_geometry_group_pin_type(pin.key)) {
                const Group_boundary_link& link = boundary_links[pin.links.front()];
                return fmt::format(
                    "the link of '{}' to '{}' is of type {}, which goes through no group; select both nodes or neither",
                    boundary_nodes[link.source_node].name, boundary_nodes[link.sink_node].name, geometry_pin_type_name(pin.key)
                );
            }
        }
    }
    for (const std::size_t i : boundary.members) {
        out_replacement.removed.push_back(nodes[i]);
    }
    for (const std::size_t i : boundary.left_out) {
        out_replacement.left_out.push_back(nodes[i]);
    }

    // The nodes keep their positions in the group; the interface nodes stand in a column on either side.
    Bounds                             bounds;
    float                              right_edge = -FLT_MAX;
    std::map<std::size_t, std::size_t> member_index; // by index in the level
    for (const std::shared_ptr<Geometry_graph_node>& node : out_replacement.removed) {
        member_index.emplace(node_index.at(node.get()), member_index.size());
        if (const std::optional<Geometry_grouping_level::Place> place = level.find_place(*node); place.has_value()) {
            bounds.add(place->position);
            right_edge = std::max(right_edge, place->position.x + ((place->width > 0.0f) ? place->width : c_column_width));
        }
    }
    json asset = write_graph_asset_json(out_replacement.removed, level.graph);
    const auto add_interface_nodes = [&](const Geometry_group_direction direction, const std::vector<Group_interface_pin>& pins, const float x) {
        float next_y = -FLT_MAX;
        for (std::size_t i = 0, end = pins.size(); i < end; ++i) {
            const Group_boundary_link& first      = boundary_links[pins[i].links.front()];
            const Group_boundary_node& inner_node = boundary_nodes[(direction == Geometry_group_direction::input) ? first.sink_node : first.source_node];
            const float                y          = std::max(next_y, inner_node.y);
            const bool has_preview = (direction == Geometry_group_direction::input) && !is_geometry_group_value_type(pins[i].key);
            next_y = y + (has_preview ? c_preview_spacing : c_interface_spacing);
            std::optional<json> default_value; // so that an unlinked instance is what the nodes were
            if ((direction == Geometry_group_direction::input) && is_geometry_group_value_type(pins[i].key)) {
                default_value = get_payload_value(pins[i].key, nodes[first.source_node]->get_output(first.source_slot));
                if (!default_value.has_value()) {
                    default_value = get_parameter_value(*nodes[first.sink_node], first.sink_slot);
                    if (default_value.has_value() && !is_geometry_group_value(pins[i].key, default_value.value())) {
                        default_value.reset(); // the value of a sink of another type
                    }
                }
            }
            asset["nodes"].push_back(make_interface_node_json(direction, pins[i], i, bounds.is_empty ? std::optional<ImVec2>{} : ImVec2{x, y}, default_value));
        }
    };
    const std::size_t member_count = out_replacement.removed.size();
    add_interface_nodes(Geometry_group_direction::input,  boundary.inputs,  bounds.min.x - c_column_width);
    add_interface_nodes(Geometry_group_direction::output, boundary.outputs, right_edge + c_column_gap);
    asset["links"] = json::array();
    for (const Group_link& link : boundary.inner_links) {
        json link_json{
            {"source_node", link.source.node.has_value() ? member_index.at(link.source.node.value()) : (member_count + link.source.slot)},
            {"source_slot", link.source.node.has_value() ? link.source.slot : std::size_t{0}},
            {"sink_node",   link.sink.node.has_value() ? member_index.at(link.sink.node.value()) : (member_count + boundary.inputs.size() + link.sink.slot)},
            {"sink_slot",   link.sink.node.has_value() ? link.sink.slot : std::size_t{0}}
        };
        if (link.sink.node.has_value()) { // the link to an output is new; the wire is that of the outer link
            write_graph_link_layout(*links[link.link], link_json);
        }
        asset["links"].push_back(std::move(link_json));
    }

    out_replacement.groups = level.groups;
    const std::string wanted_label = label.empty() ? std::string{"Group"} : label;
    const bool        is_free      = std::ranges::none_of(out_replacement.groups.get_entries(), [&wanted_label](const std::shared_ptr<const Embedded_group>& entry) {
        return get_embedded_group_label(*entry) == wanted_label;
    });
    asset["label"] = is_free ? wanted_label : make_unique_group_label(wanted_label, out_replacement.groups);
    std::shared_ptr<const Embedded_group> entry;
    std::string                           refusal = make_embedded_group_entry(out_replacement.groups, asset, lookup, entry);
    if (refusal.empty()) {
        entry = out_replacement.groups.add(entry, refusal);
    }
    if (!refusal.empty()) {
        return refusal;
    }
    const std::shared_ptr<Geometry_graph_node> node  = make_geometry_graph_node(context, out_replacement.groups, entry->name);
    const std::shared_ptr<Group_node>          group = as_group(node);
    if (refusal = refuse_group_content(*group); !refusal.empty()) {
        return fmt::format("the new group: {}", refusal);
    }
    if (!bounds.is_empty) {
        const ImVec2 middle = bounds.get_middle();
        node->set_canvas_position(middle.x, middle.y);
    }
    out_replacement.added.push_back(node);
    out_replacement.description = fmt::format("Geometry graph group {} nodes as '{}'", member_count, group->get_label());
    for (const Group_link& link : boundary.outer_links) {
        erhe::graph::Pin& source = link.source.node.has_value()
            ? nodes[link.source.node.value()]->get_output_pins().at(link.source.slot)
            : node->get_output_pins().at(link.source.slot);
        erhe::graph::Pin& sink = link.sink.node.has_value()
            ? nodes[link.sink.node.value()]->get_input_pins().at(link.sink.slot)
            : node->get_input_pins().at(link.sink.slot);
        const bool is_shared = !link.sink.node.has_value() && (boundary.inputs[link.sink.slot].links.size() > 1); // several wires become one
        out_replacement.links.push_back(make_link(source, sink, is_shared ? Graph_link_routing{} : get_graph_link_routing(*links[link.link])));
    }
    return {};
}

namespace {

// Builds the nodes and links that take the place of one instance.
class Ungrouper
{
public:
    Ungrouper(App_context& context, const Geometry_grouping_level& level, const std::shared_ptr<Group_node>& group, Geometry_node_replacement& replacement)
        : m_context    {context}
        , m_level      {level}
        , m_group      {group}
        , m_replacement{replacement}
    {
    }

    [[nodiscard]] auto plan(const json& asset) -> std::string
    {
        make_nodes(asset);
        for (const std::shared_ptr<Geometry_graph_node>& node : m_replacement.added) {
            const std::shared_ptr<Group_node> nested = as_group(node); // which read its file again
            if (const std::string refusal = nested ? refuse_group_content(*nested) : std::string{}; !refusal.empty()) {
                return fmt::format("the group '{}' in it: {}", node->get_name(), refusal);
            }
        }
        read_links(asset);
        for (const Inner_link& link : m_links) {
            if (m_nodes[link.sink_node]) {
                connect(link, m_nodes[link.sink_node]->get_input_pins().at(link.sink_slot), link.routing);
            }
        }
        connect_outputs();
        apply_values();
        return m_refusal;
    }

private:
    class Inner_link
    {
    public:
        std::size_t        source_node{0}; // index in the asset
        std::size_t        source_slot{0};
        std::size_t        sink_node  {0};
        std::size_t        sink_slot  {0};
        Graph_link_routing routing;
    };

    [[nodiscard]] static auto find_slot(const std::vector<Geometry_group_pin>& pins, const std::string& name) -> std::size_t
    {
        return static_cast<std::size_t>(std::ranges::find(pins, name, &Geometry_group_pin::name) - pins.begin());
    }

    // A null node stands for each interface node.
    void make_nodes(const json& asset)
    {
        Bounds bounds;
        Bounds interface_bounds;
        for (const json& node_json : asset["nodes"]) {
            const std::string type_name    = node_json["type"].get<std::string>();
            const bool        is_input     = (type_name == "group_input");
            const bool        is_interface = is_input || (type_name == "group_output");
            const json        parameters   = node_json.value("parameters", json::object());
            m_input_slots .push_back({});
            m_output_slots.push_back({});
            m_positions.push_back({});
            if (node_json.contains("x") && node_json.contains("y")) {
                m_positions.back() = ImVec2{get_json_number<float>(node_json["x"]), get_json_number<float>(node_json["y"])};
                (is_interface ? interface_bounds : bounds).add(m_positions.back().value());
            }
            if (is_interface) {
                Geometry_group_pin pin;
                static_cast<void>(read_geometry_group_pin(parameters, is_input ? Geometry_group_direction::input : Geometry_group_direction::output, pin)); // it loaded
                (is_input ? m_input_slots : m_output_slots).back() = find_slot(is_input ? m_group->get_group_pins().inputs : m_group->get_group_pins().outputs, pin.name);
                m_nodes.push_back({});
                continue;
            }
            const std::shared_ptr<Geometry_graph_node> node = make_saved_geometry_graph_node(m_context, m_replacement.groups, type_name, parameters);
            node->read_parameters(parameters);
            read_graph_node_layout(*node, node_json);
            if (type_name == c_shape_output_type) {
                m_shape_output = m_nodes.size();
            }
            m_nodes.push_back(node);
            m_replacement.added.push_back(node);
        }
        // The middle of the nodes comes where the instance is, which is where Group Selected puts an instance.
        const ImVec2 position = m_level.find_place(*m_group).value_or(Geometry_grouping_level::Place{}).position;
        const ImVec2 middle   = (bounds.is_empty ? interface_bounds : bounds).get_middle();
        m_offset = ImVec2{position.x - middle.x, position.y - middle.y};
        std::size_t unplaced_count = 0;
        for (std::size_t i = 0, end = m_nodes.size(); i < end; ++i) {
            if (m_positions[i].has_value()) {
                m_positions[i]->x += m_offset.x;
                m_positions[i]->y += m_offset.y;
            } else {
                m_positions[i] = ImVec2{position.x + (static_cast<float>(unplaced_count % 4) * c_column_width), position.y + (static_cast<float>(unplaced_count / 4) * c_row_height)};
                ++unplaced_count;
            }
            if (m_nodes[i]) {
                m_nodes[i]->set_canvas_position(m_positions[i]->x, m_positions[i]->y);
            }
        }
    }

    void read_links(const json& asset)
    {
        for (const json& link_json : asset.value("links", json::array())) {
            erhe::graph::Link link; // takes the routing alone
            static_cast<void>(read_graph_link_layout(link, link_json)); // the load told of malformed ones
            Inner_link inner_link{
                .source_node = get_json_number<std::size_t>(link_json["source_node"]),
                .source_slot = read_json_number(link_json, "source_slot", std::size_t{0}),
                .sink_node   = get_json_number<std::size_t>(link_json["sink_node"]),
                .sink_slot   = read_json_number(link_json, "sink_slot", std::size_t{0}),
                .routing     = get_graph_link_routing(link)
            };
            for (erhe::graph::Link_mid_point& mid_point : inner_link.routing.mid_points) {
                mid_point.position_x += m_offset.x;
                mid_point.position_y += m_offset.y;
            }
            m_links.push_back(std::move(inner_link));
        }
    }

    // Two links that become one may convert twice, which one link does not: bool to int to float.
    void add_link(erhe::graph::Pin& source, erhe::graph::Pin& sink, const Graph_link_routing& routing)
    {
        if (!are_geometry_pin_keys_compatible(source.get_key(), sink.get_key())) {
            m_refusal = fmt::format(
                "without the group, the {} output '{}' of '{}' would feed the {} input '{}' of '{}'; those types do not link",
                geometry_pin_type_name(source.get_key()), source.get_name(), source.get_owner_node()->get_name(),
                geometry_pin_type_name(sink  .get_key()), sink  .get_name(), sink  .get_owner_node()->get_name()
            );
            return;
        }
        m_replacement.links.push_back(make_link(source, sink, Graph_link_routing{routing}));
    }

    // Links sink to what the source of an inner link stands for; routing is that of the wire at the sink.
    void connect(const Inner_link& link, erhe::graph::Pin& sink, const Graph_link_routing& routing)
    {
        const auto choose = [&routing](const Graph_link_routing& other) { return (routing == Graph_link_routing{}) ? other : routing; };
        if (const std::shared_ptr<Geometry_graph_node>& source = m_nodes[link.source_node]; source) {
            add_link(source->get_output_pins().at(link.source_slot), sink, choose(link.routing));
            return;
        }
        const std::size_t slot = m_input_slots[link.source_node].value(); // the only interface nodes with an output
        const std::vector<erhe::graph::Link*>& outer_links = m_group->get_input_pins().at(slot).get_links();
        for (const erhe::graph::Link* const outer_link : outer_links) {
            add_link(*outer_link->get_source(), sink, choose(get_graph_link_routing(*outer_link)));
        }
        const Geometry_group_pin& input = m_group->get_group_pins().inputs.at(slot);
        if (!outer_links.empty() || !is_geometry_group_value_type(input.key)) {
            return;
        }
        // The value of the instance: a new instance takes it as its own, other nodes from a constant.
        const json&                                value     = m_group->get_input_value(input);
        const std::shared_ptr<Geometry_graph_node> sink_node = get_shared(sink);
        if (const std::shared_ptr<Group_node> nested = as_group(sink_node); nested && (std::ranges::find(m_nodes, sink_node) != m_nodes.end())) {
            const Geometry_group_pin& nested_input = nested->get_group_pins().inputs.at(sink.get_slot());
            const bool                is_converted = value.is_boolean() && (nested_input.key == Geometry_pin_key::int_value);
            m_values[nested][nested_input.name] = is_converted ? json(value.get<bool>() ? 1 : 0) : value;
            return;
        }
        if (const std::shared_ptr<Geometry_graph_node> constant = get_constant(link.source_node, input, value); constant) {
            add_link(constant->get_output_pins().front(), sink, choose({}));
        }
    }

    // One for each input, where its interface node was; null for a value that is no material, and with a refusal.
    [[nodiscard]] auto get_constant(const std::size_t interface_node, const Geometry_group_pin& input, const json& value) -> std::shared_ptr<Geometry_graph_node>
    {
        if (const std::map<std::size_t, std::shared_ptr<Geometry_graph_node>>::const_iterator known = m_constants.find(interface_node); known != m_constants.end()) {
            return known->second;
        }
        std::string type_name;
        std::string parameter{"value"};
        switch (input.key) {
            case Geometry_pin_key::float_value: type_name = "float";   break;
            case Geometry_pin_key::int_value:   type_name = "integer"; break;
            case Geometry_pin_key::vec3_value:  type_name = "vector";  break;
            case Geometry_pin_key::bool_value:  type_name = "bool";    break;
            case Geometry_pin_key::material: {
                if (value.get_ref<const std::string&>().empty()) {
                    return {};
                }
                type_name = "material";
                parameter = "material";
                break;
            }
            default: {
                m_refusal = fmt::format("no constant node can take over the {} value of the input '{}'; link that input first", geometry_pin_type_name(input.key), input.name);
                return {};
            }
        }
        const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(m_context, type_name);
        node->read_parameters(json{{parameter, value}});
        node->set_canvas_position(m_positions[interface_node]->x, m_positions[interface_node]->y);
        m_constants.emplace(interface_node, node);
        m_replacement.added.push_back(node);
        return node;
    }

    // Takes the place of the mesh output that the shape_output gives the instance, as that node has no output pin.
    [[nodiscard]] auto get_shape_mesh() -> Geometry_graph_node&
    {
        if (!m_shape_mesh) {
            const std::size_t        index = m_shape_output.value();
            const Shape_output_node& shape = static_cast<const Shape_output_node&>(*m_nodes[index]);
            m_shape_mesh = make_geometry_graph_node(m_context, "part_to_geometry");
            m_shape_mesh->read_parameters(json{{"hard_edge_angle", shape.get_crease_degrees()}});
            m_shape_mesh->set_canvas_position(m_positions[index]->x + c_column_width, m_positions[index]->y);
            m_replacement.added.push_back(m_shape_mesh);
            for (const Inner_link& link : m_links) {
                if ((link.sink_node == index) && (link.sink_slot == Shape_output_node::c_mesh_slot)) {
                    connect(link, m_shape_mesh->get_input_pins().front(), Graph_link_routing{});
                }
            }
        }
        return *m_shape_mesh;
    }

    // The links of each pin the instance feeds, in the order the pin has them.
    void connect_outputs()
    {
        std::vector<erhe::graph::Pin*> sinks;
        for (const erhe::graph::Pin& pin : m_group->get_output_pins()) {
            for (const erhe::graph::Link* const link : pin.get_links()) {
                if (std::ranges::find(sinks, link->get_sink()) == sinks.end()) {
                    sinks.push_back(link->get_sink());
                }
            }
        }
        for (erhe::graph::Pin* const sink : sinks) {
            for (const erhe::graph::Link* const outer_link : sink->get_links()) {
                erhe::graph::Pin& source = *outer_link->get_source();
                if (source.get_owner_node() != m_group.get()) {
                    m_replacement.links.push_back(make_link(source, *sink, get_graph_link_routing(*outer_link)));
                    continue;
                }
                if (std::ranges::find(m_output_slots, std::optional<std::size_t>{source.get_slot()}) == m_output_slots.end()) {
                    add_link(get_shape_mesh().get_output_pins().front(), *sink, get_graph_link_routing(*outer_link));
                    continue;
                }
                for (const Inner_link& link : m_links) {
                    if (m_output_slots[link.sink_node] == source.get_slot()) { // a group_input has links to its seed pin
                        const Graph_link_routing outer_routing = get_graph_link_routing(*outer_link);
                        connect(link, *sink, (outer_routing == Graph_link_routing{}) ? link.routing : outer_routing);
                    }
                }
            }
        }
    }

    void apply_values()
    {
        for (const auto& [node, added_values] : m_values) {
            json parameters = json::object();
            node->write_parameters(parameters);
            json values = parameters["values"];
            values.update(added_values);
            node->read_parameters(json{{"values", std::move(values)}});
        }
    }

    App_context&                                                m_context;
    const Geometry_grouping_level&                              m_level;
    std::shared_ptr<Group_node>                                 m_group;
    Geometry_node_replacement&                                  m_replacement;
    std::vector<std::shared_ptr<Geometry_graph_node>>           m_nodes;     // parallel to the nodes of the asset
    std::vector<std::optional<std::size_t>>                     m_input_slots;  // of the pin a group_input is; unset for the other nodes
    std::vector<std::optional<std::size_t>>                     m_output_slots; // of the pin a group_output is
    std::optional<std::size_t>                                  m_shape_output; // index of that node
    std::shared_ptr<Geometry_graph_node>                        m_shape_mesh;   // get_shape_mesh()
    std::vector<std::optional<ImVec2>>                          m_positions; // in the level
    std::vector<Inner_link>                                     m_links;
    ImVec2                                                      m_offset{0.0f, 0.0f};
    std::map<std::size_t, std::shared_ptr<Geometry_graph_node>> m_constants; // by index of the group_input node
    std::map<std::shared_ptr<Group_node>, json>                 m_values;    // for new instances, by input name
    std::string                                                 m_refusal;
};

} // anonymous namespace

auto plan_ungroup(
    App_context&                       context,
    const Geometry_grouping_level&     level,
    const std::shared_ptr<Group_node>& group,
    Geometry_node_replacement&         out_replacement
) -> std::string
{
    out_replacement = Geometry_node_replacement{};
    if (group->holds_unsaved_edits()) {
        return c_unsaved_edits_refusal;
    }
    if (std::string refusal = refuse_group_content(*group); !refusal.empty()) {
        return refusal;
    }
    if (group->get_run() == Group_run::for_each_index) {
        return "it runs once per index, which its nodes alone do not; turn that off first";
    }
    out_replacement.groups = level.groups;
    std::string refusal;
    // A file names its entries by itself; they join the level under content names, as at an Embed.
    const Geometry_group_definition       definition = group->get_definition();
    std::shared_ptr<const Embedded_group> entry      = definition.entry;
    if (!entry) {
        Embedded_group_table table;
        refusal = embed_group_asset(table, definition.file->root, get_geometry_group_lookup(), entry);
        if (!refusal.empty()) {
            return refusal;
        }
    }
    std::vector<std::shared_ptr<const Embedded_group>> closure;
    for (const std::shared_ptr<const Embedded_group>& nested : entry->groups) {
        collect_embedded_group_closure(nested, closure);
    }
    for (const std::shared_ptr<const Embedded_group>& nested : closure) {
        if (!out_replacement.groups.add(nested, refusal)) {
            return refusal;
        }
    }
    out_replacement.removed.push_back(group);
    out_replacement.description = fmt::format("Geometry graph ungroup '{}'", group->get_name());
    return Ungrouper{context, level, group, out_replacement}.plan(entry->asset);
}

} // namespace editor
