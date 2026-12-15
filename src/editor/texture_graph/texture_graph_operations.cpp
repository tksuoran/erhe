#include "texture_graph/texture_graph_operations.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/texture_graph_window.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_texgen/node_descriptor.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <optional>

namespace editor {

Texture_graph_arity_operation::Texture_graph_arity_operation(
    Texture_graph_window&                           window,
    const std::shared_ptr<Graph_texture>&           asset,
    const std::shared_ptr<Texture_descriptor_node>& node,
    const std::size_t                               arity
)
    : m_window     {window}
    , m_asset      {asset}
    , m_node       {node}
    , m_after_arity{arity}
{
    set_description(fmt::format("{} set arity of '{}' to {}", Texture_graph_op_traits::label, node->get_name(), arity));
}

auto Texture_graph_arity_operation::capture_links() const -> std::vector<Texture_graph_link_record>
{
    std::vector<Texture_graph_link_record> links;
    for (erhe::graph::Pin& pin : m_node->get_input_pins()) {
        for (erhe::graph::Link* link : pin.get_links()) {
            links.push_back(make_graph_link_record<Texture_graph_node>(link->get_source(), link->get_sink()));
        }
    }
    for (erhe::graph::Pin& pin : m_node->get_output_pins()) {
        for (erhe::graph::Link* link : pin.get_links()) {
            links.push_back(make_graph_link_record<Texture_graph_node>(link->get_source(), link->get_sink()));
        }
    }
    return links;
}

void Texture_graph_arity_operation::disconnect_links(const std::vector<Texture_graph_link_record>& links)
{
    for (const Texture_graph_link_record& record : links) {
        erhe::graph::Pin* source_pin = nullptr;
        erhe::graph::Pin* sink_pin   = nullptr;
        if (record.resolve(Texture_graph_op_traits::label, source_pin, sink_pin)) {
            static_cast<void>(m_window.disconnect_pins(*m_asset, source_pin, sink_pin));
        }
    }
}

void Texture_graph_arity_operation::connect_links(const std::vector<Texture_graph_link_record>& links)
{
    for (const Texture_graph_link_record& record : links) {
        erhe::graph::Pin* source_pin = nullptr;
        erhe::graph::Pin* sink_pin   = nullptr;
        if (record.resolve(Texture_graph_op_traits::label, source_pin, sink_pin)) {
            static_cast<void>(m_window.connect_pins(*m_asset, source_pin, sink_pin));
            set_graph_link_routing(source_pin, sink_pin, record.routing);
        }
    }
}

void Texture_graph_arity_operation::execute(App_context&)
{
    m_before_arity      = m_node->get_arity();
    m_before_parameters = m_node->dump_parameters();
    m_before_links      = capture_links();

    // A kept pin keeps its name and key; only its slot moves (Generic_range::map_slot()).
    const erhe::texgen::Generic_layout& layout = m_node->get_generic_layout();
    std::vector<Texture_graph_link_record> after_links;
    for (const Texture_graph_link_record& record : m_before_links) {
        Texture_graph_link_record mapped = record;
        if (record.source_node.get() == m_node.get()) {
            const std::optional<std::size_t> slot = layout.outputs.map_slot(record.source_pin.slot, m_before_arity, m_after_arity);
            if (!slot.has_value()) {
                continue;
            }
            mapped.source_pin.slot = slot.value();
        }
        if (record.sink_node.get() == m_node.get()) {
            const std::optional<std::size_t> slot = layout.inputs.map_slot(record.sink_pin.slot, m_before_arity, m_after_arity);
            if (!slot.has_value()) {
                continue;
            }
            mapped.sink_pin.slot = slot.value();
        }
        after_links.push_back(std::move(mapped));
    }

    disconnect_links(m_before_links);
    m_node->set_arity(m_after_arity);
    connect_links(after_links);
    m_node->set_committed_parameters(m_node->dump_parameters());
}

void Texture_graph_arity_operation::undo(App_context&)
{
    disconnect_links(capture_links());
    m_node->set_arity(m_before_arity);
    m_node->read_parameters(nlohmann::json::parse(m_before_parameters)); // the values of the parameters the undone arity dropped
    connect_links(m_before_links);
    m_node->set_committed_parameters(m_before_parameters);
}

} // namespace editor
