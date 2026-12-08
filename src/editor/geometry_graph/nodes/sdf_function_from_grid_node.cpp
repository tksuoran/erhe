#include "geometry_graph/nodes/sdf_function_from_grid_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_voxel/grid_function.hpp"
#include "erhe_voxel/voxel.hpp"

#include <imgui/imgui.h>

#include <memory>

namespace editor {

Sdf_function_from_grid_node::Sdf_function_from_grid_node()
    : Geometry_graph_node{"SDF Function from Grid"}
{
    make_input_pin (Geometry_pin_key::sdf,          "sdf");
    make_output_pin(Geometry_pin_key::sdf_function, "function");
}

void Sdf_function_from_grid_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::voxel::Grid> grid = get_input(0).get_sdf();
    if (!grid) {
        set_output(0, Geometry_payload{});
        return;
    }
    // Grids on pins are immutable by convention, so the function shares the input grid.
    set_output(0, Geometry_payload{.value = std::shared_ptr<const erhe::sdf::Sdf_function>{std::make_shared<erhe::voxel::Grid_function>(grid)}});
}

void Sdf_function_from_grid_node::imgui()
{
    const std::shared_ptr<const erhe::sdf::Sdf_function> function = get_output(0).get_sdf_function();
    if (function) {
        graph_text_line();
        ImGui::Text("Narrow band: %.3f", function->get_clamp_distance());
    }
}

}
