#include "schematic/schematic_driver.hpp"
#include "schematic/scene_schematic.hpp"

#include "erhe_graph/node.hpp"

namespace editor {

Schematic_driver::Schematic_driver(Scene_schematic& schematic)
    : m_schematic{schematic}
{
}

void Schematic_driver::begin()
{
    m_schematic.update();
    for (const std::shared_ptr<Geometry_graph_node>& node : m_schematic.get_nodes()) {
        if (Schematic_piece_node* const piece = dynamic_cast<Schematic_piece_node*>(node.get()); piece != nullptr) {
            piece->release_values();
        }
    }
}

void Schematic_driver::evaluate(const std::span<const Schematic_piece_values> pieces, std::vector<Schematic_piece_values>& out_driven)
{
    for (const Schematic_piece_values& entry : pieces) {
        entry.piece->set_values(entry.values);
    }
    Geometry_graph& graph = m_schematic.graph();
    if (graph.is_evaluation_needed()) {
        graph.evaluate();
    }
    out_driven.clear();
    for (erhe::graph::Node* const node : graph.get_nodes()) { // in the order of evaluation
        Schematic_piece_node* const piece = dynamic_cast<Schematic_piece_node*>(node);
        if ((piece != nullptr) && piece->is_asked_for_other_values()) {
            out_driven.push_back(
                Schematic_piece_values{
                    .piece  = std::dynamic_pointer_cast<Schematic_piece_node>(piece->node_from_this()),
                    .values = piece->get_linked_values()
                }
            );
        }
    }
}

void Schematic_driver::accept_linked_values()
{
    for (const std::shared_ptr<Geometry_graph_node>& node : m_schematic.get_nodes()) {
        if (Schematic_piece_node* const piece = dynamic_cast<Schematic_piece_node*>(node.get()); piece != nullptr) {
            piece->accept_linked_values();
        }
    }
}

void Schematic_driver::forget_accepted_values()
{
    for (const std::shared_ptr<Geometry_graph_node>& node : m_schematic.get_nodes()) {
        if (Schematic_piece_node* const piece = dynamic_cast<Schematic_piece_node*>(node.get()); piece != nullptr) {
            piece->forget_accepted_values();
        }
    }
}

} // namespace editor
