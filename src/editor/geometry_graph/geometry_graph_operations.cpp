#include "geometry_graph/geometry_graph_operations.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "geometry_graph/geometry_graph_services.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"

#include <algorithm>

namespace editor {

auto edit_geometry_graph_node_parameters(
    App_context&                                context,
    const std::shared_ptr<Geometry_graph_node>& node,
    const nlohmann::json&                       parameters,
    std::string&                                out_refusal
) -> Operation_outcome
{
    if (!node) {
        out_refusal = "no node";
        return Operation_outcome::refused;
    }
    out_refusal = node->refuse_parameters(parameters);
    if (!out_refusal.empty()) {
        return Operation_outcome::refused;
    }
    std::string before_parameters = node->dump_parameters();
    node->read_parameters(parameters); // marks the node dirty
    const std::shared_ptr<Operation> operation = node->make_parameter_operation(std::move(before_parameters), node->dump_parameters());
    const Operation_outcome          outcome   = context.geometry_graph_services->record_applied(operation);
    if (outcome == Operation_outcome::refused) {
        out_refusal = operation->get_error();
    }
    return outcome;
}

void Geometry_graph_display_designation_operation::apply(App_context& context, const std::size_t display_id, const std::size_t ghost_id)
{
    m_graph_mesh->graph().set_display_node_id(display_id);
    m_graph_mesh->graph().set_ghost_node_id(ghost_id);
    if (context.app_message_bus != nullptr) {
        context.app_message_bus->graph_mesh_binding_changed.queue_message(Graph_mesh_binding_changed_message{});
    }
}

Geometry_graph_group_definition_operation::Geometry_graph_group_definition_operation(
    std::string&&                                description,
    const std::shared_ptr<Geometry_graph_level>& level,
    const std::shared_ptr<Group_node>&           node,
    const std::shared_ptr<const Embedded_group>& entry
)
    : m_level       {level}
    , m_node        {node}
    , m_before      {node->get_definition()}
    , m_group_before{node->get_group_definition()}
    , m_name_before {node->get_name()}
    , m_after       {.path = {}, .entry = entry, .file = {}}
{
    set_description(std::move(description));
}

void Geometry_graph_group_definition_operation::apply(const Geometry_group_definition& definition, const std::shared_ptr<Group_definition>& group_definition)
{
    m_node->switch_definition(definition, group_definition);
    note_geometry_group_arrival(*m_level, *m_node);
    if (m_level->get_group()) {
        m_level->get_group()->on_inner_nodes_changed();
    }
}

void Geometry_graph_group_definition_operation::execute(App_context&)
{
    apply(m_after, m_group_after);
    m_group_after = m_node->get_group_definition();
}

void Geometry_graph_group_definition_operation::undo(App_context&)
{
    apply(m_before, m_group_before);
    m_node->set_name(m_name_before);
}

auto Geometry_graph_group_definition_operation::drop_edits(const Edit_filter& filter) -> Dropped_edits
{
    return filter(*m_node) ? Dropped_edits::all : Dropped_edits::none;
}

Geometry_graph_replace_nodes_operation::Geometry_graph_replace_nodes_operation(
    std::string&&                                       description,
    Geometry_graph_window&                              window,
    const std::shared_ptr<Geometry_graph_level>&        level,
    std::vector<std::shared_ptr<Geometry_graph_node>>&& removed,
    std::vector<std::shared_ptr<Geometry_graph_node>>&& added,
    std::vector<Geometry_graph_link_record>&&           links
)
    : m_window {window}
    , m_level  {level}
    , m_present{std::move(removed)}
    , m_absent {std::move(added)}
    , m_links  {std::move(links)}
{
    set_description(std::move(description));
}

void Geometry_graph_replace_nodes_operation::exchange()
{
    const auto is_present = [this](const erhe::graph::Node* const node) {
        return std::ranges::any_of(m_present, [node](const std::shared_ptr<Geometry_graph_node>& present) { return present.get() == node; });
    };
    // The links as they are: of the nodes that go, and of each pin the exchange touches.
    std::vector<Geometry_graph_link_record> before;
    std::vector<erhe::graph::Pin*>          staying_sinks;
    const auto add_staying_sink = [&](erhe::graph::Pin* const sink) {
        if (!is_present(sink->get_owner_node()) && (std::ranges::find(staying_sinks, sink) == staying_sinks.end())) {
            staying_sinks.push_back(sink);
        }
    };
    const auto record_links = [&before](const erhe::graph::Pin& sink) {
        for (erhe::graph::Link* const link : sink.get_links()) {
            Geometry_graph_link_record record = make_graph_link_record<Geometry_graph_node>(link->get_source(), link->get_sink());
            record.routing = get_graph_link_routing(*link);
            before.push_back(std::move(record));
        }
    };
    for (const std::shared_ptr<Geometry_graph_node>& node : m_present) {
        for (const erhe::graph::Pin& pin : node->get_input_pins()) {
            record_links(pin);
        }
        for (const erhe::graph::Pin& pin : node->get_output_pins()) {
            for (const erhe::graph::Link* const link : pin.get_links()) {
                add_staying_sink(link->get_sink());
            }
        }
    }
    for (const Geometry_graph_link_record& record : m_links) {
        if (std::ranges::find(m_absent, record.sink_node) != m_absent.end()) {
            continue;
        }
        if (erhe::graph::Pin* const sink = resolve_graph_pin_record(record.sink_node->get_input_pins(), record.sink_pin); sink != nullptr) {
            add_staying_sink(sink);
        }
    }
    const std::size_t first_staying = before.size();
    for (const erhe::graph::Pin* const sink : staying_sinks) {
        record_links(*sink);
    }
    // A pin takes its links in the order they are connected: the links that stay are connected again among the others.
    for (std::size_t i = first_staying, end = before.size(); i < end; ++i) {
        erhe::graph::Pin* const source = resolve_graph_pin_record(before[i].source_node->get_output_pins(), before[i].source_pin);
        erhe::graph::Pin* const sink   = resolve_graph_pin_record(before[i].sink_node  ->get_input_pins (), before[i].sink_pin);
        if ((source != nullptr) && (sink != nullptr)) {
            m_window.disconnect_pins(*m_level, source, sink);
        }
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : m_present) {
        m_window.erase_node(*m_level, node);
    }
    for (const std::shared_ptr<Geometry_graph_node>& node : m_absent) {
        m_window.insert_node(*m_level, node);
    }
    for (const Geometry_graph_link_record& record : m_links) {
        erhe::graph::Pin* source = nullptr;
        erhe::graph::Pin* sink   = nullptr;
        if (record.resolve(Geometry_graph_op_traits::label, source, sink) && m_window.connect_pins(*m_level, source, sink)) {
            erhe::graph::Link* const link = sink->get_links().back();
            link->set_mid_points  (record.routing.mid_points);
            link->set_curve_params(record.routing.curve_params);
        }
    }
    m_links = std::move(before);
    std::swap(m_present, m_absent);
}

void Geometry_graph_replace_nodes_operation::execute(App_context&)
{
    exchange();
}

void Geometry_graph_replace_nodes_operation::undo(App_context&)
{
    exchange();
}

auto Geometry_graph_replace_nodes_operation::drop_edits(const Edit_filter& filter) -> Dropped_edits
{
    const auto is_dropped = [&filter](const std::shared_ptr<Geometry_graph_node>& node) { return filter(*node); }; // all are of one level
    return (std::ranges::any_of(m_present, is_dropped) || std::ranges::any_of(m_absent, is_dropped)) ? Dropped_edits::all : Dropped_edits::none;
}

} // namespace editor
