#include "geometry_graph/geometry_graph_operations.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"

namespace editor {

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

} // namespace editor
