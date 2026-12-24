#pragma once

#include "app_context.hpp"
#include "editor_log.hpp"
#include "graph_editor/graph_editor_node.hpp"
#include "graph_editor/graph_link_routing.hpp"
#include "graph_editor/graph_operations.hpp"
#include "graph_editor/json_number.hpp"
#include "graph_editor/node_edge.hpp"
#include "operations/compound_operation.hpp"
#include "operations/operation_stack.hpp"

#include "erhe_graph/graph.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_imgui/imgui_node_editor.h"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace editor {

// Clipboard paste, multi-node removal and connect shared by the graph editors,
// parameterized on the same Traits classes as graph_operations.hpp. The
// clipboard JSON is produced by Graph_editor_window_base::copy_nodes() (nodes
// with factory type + parameters + layout + canvas position, plus the links
// among them; see serialize_nodes_json).

// Rebuilds the clipboard's nodes and links through the concrete factory as ONE
// undo step, anchoring the block's top-left corner at the given canvas position
// (relative layout preserved). Validates node types, link indices, pin slots
// and keys before mutating the live graph. make_node maps a type name and the
// saved parameters to a new node, or null for an unknown type. Returns the pasted nodes' ids (used
// to select them on the canvas), empty on refusal.
template <typename Traits, typename MakeNodeFn>
auto paste_graph_nodes(
    typename Traits::Window&                       window,
    App_context&                                   context,
    const std::shared_ptr<typename Traits::Asset>& asset,
    const nlohmann::json&                          clipboard,
    const ImVec2&                                  position,
    const MakeNodeFn&                              make_node
) -> std::vector<std::size_t>
{
    using Node    = typename Traits::Node;
    using Node_op = Graph_node_insert_remove_operation<Traits>;
    using Link_op = Graph_link_insert_remove_operation<Traits>;

    if (!clipboard.is_object() || (read_json_number(clipboard, "version", 0) != 1)) {
        log_graph_editor->warn("{} paste: unsupported clipboard content", Traits::label);
        return {};
    }

    // Build the nodes first (not yet registered) so link validation can
    // inspect their pins without mutating the live graph on failure.
    std::vector<std::shared_ptr<Node>> new_nodes;
    std::vector<ImVec2>                positions;
    ImVec2                             top_left{FLT_MAX, FLT_MAX};
    const nlohmann::json nodes_json = clipboard.value("nodes", nlohmann::json::array());
    for (const nlohmann::json& node_json : nodes_json) {
        const std::string type_name = node_json.value("type", "");
        const nlohmann::json node_parameters = (node_json.contains("parameters") && node_json["parameters"].is_object()) ? node_json["parameters"] : nlohmann::json::object();
        const std::shared_ptr<Node> node = make_node(context, type_name, node_parameters);
        if (!node) {
            log_graph_editor->warn("{} paste: unknown node type '{}'", Traits::label, type_name);
            return {};
        }
        if (node_json.contains("parameters") && node_json["parameters"].is_object()) {
            node->read_parameters(node_parameters);
        }
        node->set_ui_size(read_json_number(node_json, "width", 0.0f), read_json_number(node_json, "height", 0.0f));
        node->set_pin_label_width(read_json_number(node_json, "pin_label_width", Graph_editor_node::default_pin_label_width));
        node->set_input_pin_edge (node_json.value("input_edge",  Node_edge::left));
        node->set_output_pin_edge(node_json.value("output_edge", Node_edge::right));
        const ImVec2 node_position{read_json_number(node_json, "x", 0.0f), read_json_number(node_json, "y", 0.0f)};
        top_left.x = std::min(top_left.x, node_position.x);
        top_left.y = std::min(top_left.y, node_position.y);
        positions.push_back(node_position);
        new_nodes.push_back(node);
    }
    if (new_nodes.empty()) {
        return {};
    }

    const int node_count = static_cast<int>(new_nodes.size());
    const nlohmann::json links_json = clipboard.value("links", nlohmann::json::array());
    for (const nlohmann::json& link_json : links_json) {
        const int         source_node = read_json_number(link_json, "source_node", -1);
        const std::size_t source_slot = read_json_number(link_json, "source_slot", std::size_t{0});
        const int         sink_node   = read_json_number(link_json, "sink_node",   -1);
        const std::size_t sink_slot   = read_json_number(link_json, "sink_slot",   std::size_t{0});
        if ((source_node < 0) || (source_node >= node_count) || (sink_node < 0) || (sink_node >= node_count)) {
            log_graph_editor->warn("{} paste: link node index out of range", Traits::label);
            return {};
        }
        Node* source = new_nodes[static_cast<std::size_t>(source_node)].get();
        Node* sink   = new_nodes[static_cast<std::size_t>(sink_node)].get();
        if ((source_slot >= source->get_output_pins().size()) || (sink_slot >= sink->get_input_pins().size())) {
            log_graph_editor->warn("{} paste: link pin slot out of range", Traits::label);
            return {};
        }
        if (!asset->graph().are_keys_compatible(source->get_output_pins().at(source_slot).get_key(), sink->get_input_pins().at(sink_slot).get_key())) {
            log_graph_editor->warn("{} paste: link pin key mismatch", Traits::label);
            return {};
        }
    }

    // The nodes and links have their places before the step runs, which an entered group records whole.
    const ImVec2 translation{position.x - top_left.x, position.y - top_left.y};
    for (std::size_t i = 0, end = new_nodes.size(); i < end; ++i) {
        new_nodes[i]->set_canvas_position(positions[i].x + translation.x, positions[i].y + translation.y);
    }

    // One undo step: every node insert, then every link connect. The link
    // sinks are freshly created pins with no existing links, so there is no
    // replace-on-connect handling to do here.
    Compound_operation::Parameters parameters;
    for (const std::shared_ptr<Node>& node : new_nodes) {
        parameters.operations.push_back(std::make_shared<Node_op>(window, asset, node, Node_op::Mode::insert));
    }
    for (const nlohmann::json& link_json : links_json) {
        Node* source = new_nodes[static_cast<std::size_t>(read_json_number(link_json, "source_node", -1))].get();
        Node* sink   = new_nodes[static_cast<std::size_t>(read_json_number(link_json, "sink_node",   -1))].get();
        Graph_link_routing routing; // the defaults where the clipboard has none or a malformed one
        if (link_json.contains("mid_points")) {
            static_cast<void>(read_link_mid_points(link_json["mid_points"], routing.mid_points, translation));
        }
        if (link_json.contains("curve")) {
            static_cast<void>(read_link_curve_params(link_json["curve"], routing.curve_params));
        }
        parameters.operations.push_back(
            std::make_shared<Link_op>(
                window,
                asset,
                &source->get_output_pins().at(read_json_number(link_json, "source_slot", std::size_t{0})),
                &sink  ->get_input_pins ().at(read_json_number(link_json, "sink_slot",   std::size_t{0})),
                Link_op::Mode::insert,
                std::move(routing)
            )
        );
    }
    if (context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(parameters))) == Operation_outcome::refused) {
        return {}; // logged by the stack
    }

    std::vector<std::size_t> pasted_ids;
    pasted_ids.reserve(new_nodes.size());
    for (const std::shared_ptr<Node>& node : new_nodes) {
        pasted_ids.push_back(node->get_id());
    }
    return pasted_ids;
}

// Appends the operations that remove the given nodes and links. Each node operation records and restores its links and
// canvas position, so a link that touches a removed node is left to it.
template <typename Traits>
void collect_graph_node_removals(
    typename Traits::Window&                               window,
    const std::shared_ptr<typename Traits::Asset>&         asset,
    const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
    const std::span<erhe::graph::Link* const>              links,
    std::vector<std::shared_ptr<Operation>>&               out_operations
)
{
    using Node    = typename Traits::Node;
    using Node_op = Graph_node_insert_remove_operation<Traits>;
    using Link_op = Graph_link_insert_remove_operation<Traits>;
    const auto is_removed_node = [&nodes](const erhe::graph::Node* node) -> bool {
        return std::any_of(nodes.begin(), nodes.end(), [node](const std::shared_ptr<Graph_editor_node>& entry) { return entry.get() == node; });
    };
    // Links before nodes: undo runs in reverse, so the nodes are back when the links reconnect.
    for (erhe::graph::Link* link : links) {
        erhe::graph::Pin* const source_pin = link->get_source();
        erhe::graph::Pin* const sink_pin   = link->get_sink();
        if (is_removed_node(source_pin->get_owner_node()) || is_removed_node(sink_pin->get_owner_node())) {
            continue;
        }
        out_operations.push_back(std::make_shared<Link_op>(window, asset, source_pin, sink_pin, Link_op::Mode::remove));
    }
    for (const std::shared_ptr<Graph_editor_node>& base_node : nodes) {
        const std::shared_ptr<Node> node = std::dynamic_pointer_cast<Node>(base_node);
        if (node) {
            out_operations.push_back(std::make_shared<Node_op>(window, asset, node, Node_op::Mode::remove));
        }
    }
}

// Removes the given nodes and links as ONE undo step. Used by Cut, Delete and the Ctrl+X shortcut.
template <typename Traits>
void remove_graph_nodes(
    typename Traits::Window&                               window,
    App_context&                                           context,
    const std::shared_ptr<typename Traits::Asset>&         asset,
    const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
    const std::span<erhe::graph::Link* const>              links
)
{
    Compound_operation::Parameters parameters;
    collect_graph_node_removals<Traits>(window, asset, nodes, links, parameters.operations);
    if (parameters.operations.empty()) {
        return;
    }
    context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(parameters)));
}

// Links two pins as ONE undo step, in which a single-link sink pin loses the link it has. False when the pin types,
// a cycle or the operation stack refuse it.
template <typename Traits>
[[nodiscard]] auto connect_graph_pins(
    typename Traits::Window&                       window,
    App_context&                                   context,
    const std::shared_ptr<typename Traits::Asset>& asset,
    erhe::graph::Pin* const                        source_pin,
    erhe::graph::Pin* const                        sink_pin
) -> bool
{
    using Link_op = Graph_link_insert_remove_operation<Traits>;
    if (!asset->graph().are_keys_compatible(source_pin->get_key(), sink_pin->get_key())) {
        return false;
    }
    // Tested before there is an operation: a refused link leaves no entry on the undo stack.
    if (asset->graph().would_create_cycle(source_pin, sink_pin)) {
        log_graph_editor->warn(
            "{}: connecting '{}' to '{}' would create a cycle - refusing",
            Traits::label, source_pin->get_owner_node()->get_name(), sink_pin->get_owner_node()->get_name()
        );
        return false;
    }
    const std::shared_ptr<Operation>       insert         = std::make_shared<Link_op>(window, asset, source_pin, sink_pin, Link_op::Mode::insert);
    const std::vector<erhe::graph::Link*>& existing_links = sink_pin->get_links();
    if (sink_pin->allows_multiple_links() || existing_links.empty()) {
        return context.operation_stack->execute_now(insert) != Operation_outcome::refused;
    }
    Compound_operation::Parameters parameters;
    for (erhe::graph::Link* const link : existing_links) {
        parameters.operations.push_back(std::make_shared<Link_op>(window, asset, link->get_source(), link->get_sink(), Link_op::Mode::remove));
    }
    parameters.operations.push_back(insert);
    return context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(parameters))) != Operation_outcome::refused;
}

} // namespace editor
