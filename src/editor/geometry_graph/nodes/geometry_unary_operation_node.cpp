#include "geometry_graph/nodes/geometry_unary_operation_node.hpp"
#include "editor_log.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"

#include <imgui/imgui.h>

namespace editor {

Geometry_unary_operation_node::Geometry_unary_operation_node(const char* label, Operation operation)
    : Geometry_graph_node{label}
    , m_operation        {operation}
{
    make_input_pin(Geometry_pin_key::geometry, "in");
    make_output_pin(Geometry_pin_key::geometry, "out");
}

void Geometry_unary_operation_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_problem.clear();
    const std::shared_ptr<erhe::geometry::Geometry> source = get_input(0).get_geometry();
    if (!source) {
        set_output(0, Geometry_payload{});
        return;
    }
    // No process_for_graph() here: every wrapped operation (triangulate,
    // normalize, reverse, repair) runs its own full post-processing (connect +
    // build_edges included), so re-running them would be pure redundancy.
    std::shared_ptr<erhe::geometry::Geometry> destination = std::make_shared<erhe::geometry::Geometry>(get_name());
    try {
        m_operation(*source.get(), *destination.get());
    } catch (const erhe::geometry::Geogram_input_error& error) {
        log_graph_editor->warn("{} node: {}", get_name(), error.what());
        m_problem = error.what();
        set_output(0, Geometry_payload{});
        return;
    }
    set_output(0, Geometry_payload{.value = destination});
}

auto Geometry_unary_operation_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Geometry_unary_operation_node::take_evaluation_state(const Geometry_graph_node& from)
{
    m_problem = static_cast<const Geometry_unary_operation_node&>(from).m_problem;
}

auto Geometry_unary_operation_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (!m_problem.empty()) {
        warnings.push_back(m_problem);
    }
    return warnings;
}

void Geometry_unary_operation_node::imgui()
{
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
    graph_show_warnings(*this);
}

}
