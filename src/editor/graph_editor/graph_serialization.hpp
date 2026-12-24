#pragma once

#include "editor_log.hpp"
#include "graph_editor/graph_editor_node.hpp"
#include "graph_editor/graph_link_routing.hpp"
#include "graph_editor/json_number.hpp"
#include "graph_editor/node_edge.hpp"

#include "erhe_graph/graph.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_item/item.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <vector>

namespace editor {

class App_context;

// Payload-agnostic (de)serialization of a graph asset's node graph, shared by
// the geometry graph (Graph_mesh) and the texture graph (Graph_texture). The
// format is v1: nodes carry their factory type + parameters + canvas layout
// (position, size, pin edges); links reference node indices + pin slots and
// carry their wire routing (mid points + curve params). Everything that
// affects how the graph LOOKS is stored with the graph - the editor windows
// sync their canvases against it. See doc/editor/graph_editor.md (C4).

// A node entry's "source" object; malformed fields read as empty.
[[nodiscard]] inline auto read_graph_node_source(const nlohmann::json& source) -> Graph_node_source
{
    Graph_node_source result;
    if (const auto node = source.find("node"); (node != source.end()) && node->is_string()) {
        result.node = node->get<std::string>();
    }
    if (const auto type = source.find("type"); (type != source.end()) && type->is_string()) {
        result.type = type->get<std::string>();
    }
    if (const auto ports = source.find("ports"); (ports != source.end()) && ports->is_array()) {
        for (const nlohmann::json& port : *ports) {
            result.ports.push_back((port.is_number_integer() && is_json_number<int>(port)) ? port.get<int>() : -1);
        }
    }
    return result;
}

// The layout, the source and the canvas position of a node entry.
template <typename NodeT>
void read_graph_node_layout(NodeT& node, const nlohmann::json& node_json)
{
    node.set_ui_size(read_json_number(node_json, "width", 0.0f), read_json_number(node_json, "height", 0.0f));
    node.set_pin_label_width(read_json_number(node_json, "pin_label_width", Graph_editor_node::default_pin_label_width));
    node.set_input_pin_edge (node_json.value("input_edge",  Node_edge::left));
    node.set_output_pin_edge(node_json.value("output_edge", Node_edge::right));
    if (const auto source = node_json.find("source"); (source != node_json.end()) && source->is_object()) {
        node.set_source(read_graph_node_source(*source));
    }
    if (node_json.contains("x") && node_json.contains("y") && is_json_number<float>(node_json["x"]) && is_json_number<float>(node_json["y"])) {
        node.set_canvas_position(node_json["x"].template get<float>(), node_json["y"].template get<float>());
    }
}

// The wire routing of a link entry; false when its mid points are malformed and dropped.
[[nodiscard]] inline auto read_graph_link_layout(erhe::graph::Link& link, const nlohmann::json& link_json) -> bool
{
    const bool is_valid = !link_json.contains("mid_points") || link_routing_from_json(link, link_json["mid_points"]);
    erhe::graph::Link_curve_params curve_params;
    if (link_json.contains("curve") && read_link_curve_params(link_json["curve"], curve_params)) {
        link.set_curve_params(curve_params);
    }
    return is_valid;
}

// Mid points and curve params are optional; the defaults are none and all-zero.
inline void write_graph_link_layout(const erhe::graph::Link& link, nlohmann::json& link_json)
{
    if (!link.get_mid_points().empty()) {
        link_json["mid_points"] = link_routing_to_json(link);
    }
    const erhe::graph::Link_curve_params& curve = link.get_curve_params();
    if ((curve.tension != 0.0f) || (curve.continuity != 0.0f) || (curve.bias != 0.0f)) {
        link_json["curve"] = {curve.tension, curve.continuity, curve.bias};
    }
}

enum class Graph_json_scope : unsigned int {
    authored,
    authored_with_pin_names, // for nodes whose pins change between a save and its load: a link names its pins too
    evaluation
};

// The slot of the pin a link end names, else the saved slot; the pin count, which no pin has, for a name no pin has.
template <typename Pins>
[[nodiscard]] auto read_graph_link_slot(const nlohmann::json& link_json, const char* const slot_key, const char* const name_key, const Pins& pins) -> std::size_t
{
    const auto name = link_json.find(name_key);
    if ((name == link_json.end()) || !name->is_string()) {
        return read_json_number(link_json, slot_key, std::size_t{0});
    }
    const std::string& pin_name = name->get_ref<const std::string&>();
    for (const erhe::graph::Pin& pin : pins) {
        if (pin.get_name() == pin_name) {
            return pin.get_slot();
        }
    }
    return pins.size();
}

// Serialize the node graph to JSON. NodeT is deduced from the node vector.
// graph is non-const because erhe::graph::Graph::get_links() is non-const.
template <typename NodeT>
[[nodiscard]] auto write_graph_asset_json(
    const std::vector<std::shared_ptr<NodeT>>& nodes,
    erhe::graph::Graph&                         graph,
    Graph_json_scope                           scope = Graph_json_scope::authored
) -> nlohmann::json
{
    nlohmann::json root;
    root["version"] = 1;

    nlohmann::json nodes_json = nlohmann::json::array();
    for (const std::shared_ptr<NodeT>& node : nodes) {
        nlohmann::json node_json;
        node_json["type"] = node->get_factory_type_name();
        nlohmann::json parameters = nlohmann::json::object();
        node->write_parameters(parameters);
        node_json["parameters"] = parameters;
        if (scope != Graph_json_scope::evaluation) {
            // Node layout (Node Properties "Size" extent and "Inputs" / "Outputs"
            // pin edges); optional, defaults automatic / left / right.
            if (node->get_ui_width() > 0.0f) {
                node_json["width"] = node->get_ui_width();
            }
            if (node->get_ui_height() > 0.0f) {
                node_json["height"] = node->get_ui_height();
            }
            if (node->get_pin_label_width() != Graph_editor_node::default_pin_label_width) {
                node_json["pin_label_width"] = node->get_pin_label_width();
            }
            if (node->get_input_pin_edge() != Node_edge::left) {
                node_json["input_edge"] = node->get_input_pin_edge();
            }
            if (node->get_output_pin_edge() != Node_edge::right) {
                node_json["output_edge"] = node->get_output_pin_edge();
            }
            const Graph_node_source& source = node->get_source();
            if (!source.node.empty()) {
                node_json["source"] = {{"node", source.node}, {"type", source.type}, {"ports", source.ports}};
            }
            // Canvas position (model-side; every editor window syncs to it).
            if (node->has_canvas_position()) {
                node_json["x"] = node->get_canvas_x();
                node_json["y"] = node->get_canvas_y();
            }
        }
        nodes_json.push_back(node_json);
    }
    root["nodes"] = nodes_json;

    const auto index_of = [&nodes](const erhe::graph::Node* owner) -> int {
        for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
            if (nodes[i].get() == owner) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };

    nlohmann::json links_json = nlohmann::json::array();
    for (const std::unique_ptr<erhe::graph::Link>& link : graph.get_links()) {
        const int source_node = index_of(link->get_source()->get_owner_node());
        const int sink_node   = index_of(link->get_sink  ()->get_owner_node());
        if ((source_node < 0) || (sink_node < 0)) {
            continue;
        }
        nlohmann::json link_json{
            {"source_node", source_node},
            {"source_slot", link->get_source()->get_slot()},
            {"sink_node",   sink_node},
            {"sink_slot",   link->get_sink()->get_slot()}
        };
        if (scope != Graph_json_scope::evaluation) {
            write_graph_link_layout(*link, link_json);
        }
        if (scope == Graph_json_scope::authored_with_pin_names) {
            link_json["source_pin"] = link->get_source()->get_name();
            link_json["sink_pin"]   = link->get_sink  ()->get_name();
        }
        links_json.push_back(std::move(link_json));
    }
    root["links"] = links_json;
    return root;
}

// What a load does with a node of an unknown type and with a link that names no pin of its nodes any more.
enum class Graph_unreadable_part : unsigned int {
    refuses_graph = 0,
    is_dropped // with a warning; the rest loads
};

// read_graph_asset_json(), but a field of another type and a number out of range throw a nlohmann::json::exception, before
// the asset changes.
template <typename AssetT, typename GraphT, typename NodeT, typename MakeNodeFn, typename SetOwningFn>
auto read_graph_asset_json_or_throw(
    AssetT&               asset,
    const nlohmann::json& root,
    App_context&          context,
    const char*           log_label,
    const MakeNodeFn&     make_node,
    const SetOwningFn&    set_owning,
    const Graph_unreadable_part unreadable_part
) -> bool
{
    const bool drops = (unreadable_part == Graph_unreadable_part::is_dropped);
    if (!root.is_object()) {
        log_graph_editor->warn("{} load: root is not a JSON object", log_label);
        return false;
    }
    if (read_json_number(root, "version", 0) != 1) {
        log_graph_editor->warn("{} load: unsupported version {}", log_label, read_json_number(root, "version", 0));
        return false;
    }

    // Build the nodes first (not yet registered) so link validation can inspect
    // their pins without touching the live graph on failure.
    std::vector<std::shared_ptr<NodeT>> new_nodes;
    const nlohmann::json nodes_json = root.value("nodes", nlohmann::json::array());
    for (const nlohmann::json& node_json : nodes_json) {
        const std::string    type_name  = node_json.value("type", "");
        const nlohmann::json parameters = (node_json.contains("parameters") && node_json["parameters"].is_object()) ? node_json["parameters"] : nlohmann::json::object();
        const std::shared_ptr<NodeT> node = make_node(context, type_name, parameters);
        if (!node) {
            log_graph_editor->warn("{} load: unknown node type '{}'{}", log_label, type_name, drops ? ": the node and its links are dropped" : "");
            if (!drops) {
                return false;
            }
            new_nodes.push_back({}); // keeps the node indices of the links
            continue;
        }
        if (node_json.contains("parameters") && node_json["parameters"].is_object()) {
            node->read_parameters(parameters);
        }
        read_graph_node_layout(*node, node_json);
        new_nodes.push_back(node);
    }

    const int node_count = static_cast<int>(new_nodes.size());
    nlohmann::json links_json = nlohmann::json::array(); // those to connect
    // Names an end by its node and slot, for a node the load dropped by its index alone.
    const auto describe_end = [&new_nodes, node_count](const nlohmann::json& link_json, const int index, const char* const slot_key, const char* const name_key) -> std::string {
        const NodeT* const node = ((index >= 0) && (index < node_count)) ? new_nodes[static_cast<std::size_t>(index)].get() : nullptr;
        const std::string  pin  = link_json.contains(name_key) ? link_json[name_key].dump() : fmt::format("slot {}", read_json_number(link_json, slot_key, std::size_t{0}));
        return (node != nullptr)
            ? fmt::format("{} of node {} ({} {})", pin, index, node->get_factory_type_name(), node->dump_parameters())
            : fmt::format("{} of node {} (not loaded)", pin, index);
    };
    for (nlohmann::json link_json : root.value("links", nlohmann::json::array())) {
        const int   source_node = read_json_number(link_json, "source_node", -1);
        const int   sink_node   = read_json_number(link_json, "sink_node",   -1);
        const char* problem     = nullptr;
        if ((source_node < 0) || (source_node >= node_count) || (sink_node < 0) || (sink_node >= node_count)) {
            problem = "node index out of range";
        } else {
            const NodeT* const source = new_nodes[static_cast<std::size_t>(source_node)].get();
            const NodeT* const sink   = new_nodes[static_cast<std::size_t>(sink_node)].get();
            if ((source == nullptr) || (sink == nullptr)) {
                problem = "one of its nodes was dropped";
            } else {
                const std::size_t source_slot = read_graph_link_slot(link_json, "source_slot", "source_pin", source->get_output_pins());
                const std::size_t sink_slot   = read_graph_link_slot(link_json, "sink_slot",   "sink_pin",   sink  ->get_input_pins ());
                if ((source_slot >= source->get_output_pins().size()) || (sink_slot >= sink->get_input_pins().size())) {
                    problem = "a node has no such pin";
                } else if (!asset.graph().are_keys_compatible(source->get_output_pins().at(source_slot).get_key(), sink->get_input_pins().at(sink_slot).get_key())) {
                    problem = "incompatible pin types";
                }
                link_json["source_slot"] = source_slot;
                link_json["sink_slot"]   = sink_slot;
            }
        }
        if (problem == nullptr) {
            links_json.push_back(std::move(link_json));
            continue;
        }
        log_graph_editor->warn(
            "{} load: link from {} to {} {}: {}", log_label, 
            describe_end(link_json, source_node, "source_slot", "source_pin"), describe_end(link_json, sink_node, "sink_slot", "sink_pin"),
            drops ? "dropped" : "refused", problem
        );
        if (!drops) {
            return false;
        }
    }

    // Clear any existing content, then register the new nodes and connect links.
    GraphT& graph = asset.graph();
    std::vector<std::shared_ptr<NodeT>>& live_nodes = asset.nodes();
    const std::vector<std::shared_ptr<NodeT>> existing = live_nodes; // copy
    for (const std::shared_ptr<NodeT>& node : existing) {
        graph.unregister_node(node.get());
        node->on_removed_from_graph();
    }
    live_nodes.clear();

    constexpr uint64_t flags = erhe::Item_flags::content | erhe::Item_flags::show_in_ui;
    const std::shared_ptr<AssetT> owning = std::dynamic_pointer_cast<AssetT>(asset.shared_from_this());
    for (const std::shared_ptr<NodeT>& node : new_nodes) {
        if (!node) {
            continue;
        }
        node->enable_flag_bits(flags);
        set_owning(*node, owning);
        live_nodes.push_back(node);
        graph.register_node(node.get());
        node->mark_dirty();
    }
    // Connect links using the stored slots. Graph::connect refuses a cycle, so a
    // crafted cyclic file degrades to a dropped link rather than a permanently
    // dirty graph.
    std::size_t link_index = 0;
    for (const nlohmann::json& link_json : links_json) {
        const int         source_node = read_json_number(link_json, "source_node", -1);
        const std::size_t source_slot = read_json_number(link_json, "source_slot", std::size_t{0});
        const int         sink_node   = read_json_number(link_json, "sink_node",   -1);
        const std::size_t sink_slot   = read_json_number(link_json, "sink_slot",   std::size_t{0});
        NodeT* source = new_nodes[static_cast<std::size_t>(source_node)].get();
        NodeT* sink   = new_nodes[static_cast<std::size_t>(sink_node)].get();
        erhe::graph::Link* link = graph.connect(&source->get_output_pins().at(source_slot), &sink->get_input_pins().at(sink_slot));
        if (link == nullptr) {
            log_graph_editor->warn("{} load: link {} refused (it would create a cycle; pin types were checked above)", log_label, link_index);
        } else {
            // Wire routing back into the model; every window canvas syncs
            // from it. A malformed array is dropped with a warning (the
            // link itself stays).
            if (!read_graph_link_layout(*link, link_json)) {
                log_graph_editor->warn("{} load: link {} mid_points malformed - routing dropped", log_label, link_index);
            }
        }
        ++link_index;
    }
    graph.mark_dirty();
    log_graph_editor->info("{} '{}' loaded ({} nodes, {} links)", log_label, asset.get_name(), live_nodes.size(), links_json.size());
    return true;
}

// Rebuild asset's node graph from JSON produced by write_graph_asset_json (or
// the editor's file format). Clears any existing content first. Validates
// version, node types, pin slots and keys before mutating the live graph; a bad
// link is refused by the acyclic graph rather than accepted. Returns false
// (leaving the graph empty) on a structural error; unreadable_part says whether
// an unknown node type or a link without its pins is one. Not undoable - scene load
// only.
//
// AssetT provides graph()/nodes()/get_name()/shared_from_this(); GraphT is the
// concrete graph type (its mark_dirty() is not on the erhe::graph::Graph base);
// make_node maps a type name and the saved parameters to a new shared_ptr<NodeT> (or null for unknown);
// set_owning wires each new node back to its owning asset. log_label prefixes the
// diagnostics ("Graph texture" / "Graph mesh").
template <typename AssetT, typename GraphT, typename NodeT, typename MakeNodeFn, typename SetOwningFn>
auto read_graph_asset_json(
    AssetT&               asset,
    const nlohmann::json& root,
    App_context&          context,
    const char*           log_label,
    const MakeNodeFn&     make_node,
    const SetOwningFn&    set_owning,
    const Graph_unreadable_part unreadable_part = Graph_unreadable_part::refuses_graph
) -> bool
{
    try {
        return read_graph_asset_json_or_throw<AssetT, GraphT, NodeT>(asset, root, context, log_label, make_node, set_owning, unreadable_part);
    } catch (const nlohmann::json::exception& exception) {
        log_graph_editor->warn("{} load: malformed: {}", log_label, exception.what());
        return false;
    }
}

} // namespace editor
