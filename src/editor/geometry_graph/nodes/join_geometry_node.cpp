#include "geometry_graph/nodes/join_geometry_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_geometry/geometry.hpp"

#include <imgui/imgui.h>

namespace editor {

Join_geometry_node::Join_geometry_node()
    : Geometry_graph_node{"Join"}
{
    // Multi-input socket: all connected geometries merge (see
    // Geometry_payload::operator+=).
    make_input_pin(Geometry_pin_key::geometry, "in", true);
    make_output_pin(Geometry_pin_key::geometry, "out");
}

void Join_geometry_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::geometry::Geometry> merged = get_input(0).get_geometry();
    if (!merged) {
        set_output(0, Geometry_payload{});
        return;
    }
    // Never processed here: it is the upstream node's own geometry when one link alone carries one, and a merge is
    // processed already (Geometry_payload::operator+=).
    set_output(0, Geometry_payload{.value = merged});
}

void Join_geometry_node::imgui()
{
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
}

}
