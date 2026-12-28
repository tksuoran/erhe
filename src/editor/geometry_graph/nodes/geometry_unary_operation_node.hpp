#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include <string>
#include <vector>

namespace editor {

// Node wrapping a parameterless geometry operation with the canonical
// void op(const Geometry& source, Geometry& destination) signature
// (triangulate, normalize, reverse, repair, ambo, dual, ...).
// The label doubles as the node type shown in the UI.
class Geometry_unary_operation_node : public Geometry_graph_node
{
public:
    using Operation = void (*)(const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination);

    Geometry_unary_operation_node(const char* label, Operation operation);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_warnings          () const -> std::vector<std::string> override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void take_evaluation_state(const Geometry_graph_node& from) override;

private:
    Operation   m_operation;
    std::string m_problem; // of the last evaluation
};

}
