#include "geometry_graph/geometry_graph_operations.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"

#include <fmt/format.h>

namespace editor {

void Geometry_graph_display_designation_operation::apply(App_context& context, const std::size_t display_id, const std::size_t ghost_id)
{
    m_graph_mesh->graph().set_display_node_id(display_id);
    m_graph_mesh->graph().set_ghost_node_id(ghost_id);
    if (context.app_message_bus != nullptr) {
        context.app_message_bus->graph_mesh_binding_changed.queue_message(Graph_mesh_binding_changed_message{});
    }
}

Geometry_graph_embed_group_operation::Geometry_graph_embed_group_operation(
    const std::shared_ptr<Graph_mesh>&           graph_mesh,
    const std::shared_ptr<Group_node>&           node,
    const std::shared_ptr<const Embedded_group>& entry
)
    : m_graph_mesh {graph_mesh}
    , m_node       {node}
    , m_before     {node->get_definition()}
    , m_after      {.path = {}, .entry = entry, .file = {}}
    , m_name_before{node->get_name()}
{
    set_description(fmt::format("Geometry graph embed group '{}' of '{}'", m_before.path, node->get_name()));
}

void Geometry_graph_embed_group_operation::execute(App_context&)
{
    m_node->set_definition(m_after);
}

void Geometry_graph_embed_group_operation::undo(App_context&)
{
    m_node->set_definition(m_before);
    m_node->set_name(m_name_before);
}

} // namespace editor
