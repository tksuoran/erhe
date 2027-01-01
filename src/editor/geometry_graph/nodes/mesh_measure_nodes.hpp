#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include <string>
#include <vector>

namespace editor {

// Numbers and flags read from meshes (doc/editor/geometry_nodes.md "Mesh measure and clearance").
class Mesh_value_node : public Geometry_graph_node
{
public:
    using Geometry_graph_node::Geometry_graph_node;

    [[nodiscard]] auto get_warnings          () const -> std::vector<std::string> override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;
    void take_evaluation_state(const Geometry_graph_node& from) override;

protected:
    void show_warnings() const;

    std::vector<std::string> m_warnings; // of the last evaluation
    std::string              m_problem;  // a mesh the evaluation cannot take
};

class Mesh_measure_node : public Mesh_value_node
{
public:
    Mesh_measure_node();

    void evaluate(Geometry_graph& graph) override;
    void imgui   () override;
};

class Mesh_clearance_node : public Mesh_value_node
{
public:
    Mesh_clearance_node();

    void evaluate(Geometry_graph& graph) override;
    void imgui   () override;
};

}
