#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

namespace editor {

// sdf_function_from_grid: an sdf grid -> an SDF function that samples it (doc/editor/geometry_nodes.md "SDF").
class Sdf_function_from_grid_node : public Geometry_graph_node
{
public:
    Sdf_function_from_grid_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
};

}
