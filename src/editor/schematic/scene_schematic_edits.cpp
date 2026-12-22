#include "schematic/scene_schematic.hpp"
#include "app_context.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_operations.hpp"
#include "graph_editor/graph_clipboard.hpp"
#include "operations/operation_stack.hpp"

#include "erhe_verify/verify.hpp"

// The edits that go on the undo stack, apart from the graph itself, which the unit tests build without the stack.

namespace editor {

auto Scene_schematic::add_node_of_type(const std::string& type_name, const ImVec2* const position, std::string& out_refusal) -> Geometry_graph_node*
{
    const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(m_context, get_schematic_kind(), type_name, out_refusal);
    if (!node) {
        return nullptr;
    }
    if (position != nullptr) {
        set_node_position(*node, *position);
    }
    const std::shared_ptr<Scene_schematic> self      = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    const std::shared_ptr<Operation>       operation = std::make_shared<Schematic_node_insert_remove_operation>(
        *this, self, node, Schematic_node_insert_remove_operation::Mode::insert
    );
    if (m_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        out_refusal = operation->get_error();
        return nullptr;
    }
    return node.get();
}

void Scene_schematic::remove_node(const std::shared_ptr<Geometry_graph_node>& node)
{
    ERHE_VERIFY(std::dynamic_pointer_cast<Schematic_piece_node>(node) == nullptr);
    const std::shared_ptr<Scene_schematic> self = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    m_context.operation_stack->execute_now(
        std::make_shared<Schematic_node_insert_remove_operation>(*this, self, node, Schematic_node_insert_remove_operation::Mode::remove)
    );
}

auto Scene_schematic::set_node_parameters(
    const std::shared_ptr<Geometry_graph_node>& node,
    const nlohmann::json&                       parameters,
    std::string&                                out_refusal
) -> Operation_outcome
{
    return edit_geometry_graph_node_parameters(m_context, node, parameters, out_refusal);
}

auto Scene_schematic::connect(erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin) -> bool
{
    const std::shared_ptr<Scene_schematic> self = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    return connect_graph_pins<Schematic_op_traits>(*this, m_context, self, source_pin, sink_pin);
}

void Scene_schematic::disconnect(erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin)
{
    const std::shared_ptr<Scene_schematic> self = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    m_context.operation_stack->execute_now(
        std::make_shared<Schematic_link_insert_remove_operation>(*this, self, source_pin, sink_pin, Schematic_link_insert_remove_operation::Mode::remove)
    );
}

} // namespace editor
