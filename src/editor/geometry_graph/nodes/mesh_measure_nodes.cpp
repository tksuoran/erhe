#include "geometry_graph/nodes/mesh_measure_nodes.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_clearance.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <imgui/imgui.h>

#include <memory>

namespace editor {

namespace {

constexpr std::size_t c_volume_slot = 0;
constexpr std::size_t c_area_slot   = 1;
constexpr std::size_t c_size_slot   = 2; // x, y, z
constexpr std::size_t c_closed_slot = 5;

constexpr std::size_t c_distance_slot = 0;
constexpr std::size_t c_overlap_slot  = 1;

} // anonymous namespace

auto Mesh_value_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    warnings.insert(warnings.end(), m_warnings.begin(), m_warnings.end());
    return warnings;
}

auto Mesh_value_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Mesh_value_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Mesh_value_node& node = static_cast<const Mesh_value_node&>(from);
    m_warnings = node.m_warnings;
    m_problem  = node.m_problem;
}

void Mesh_value_node::show_warnings() const
{
    graph_show_warnings(m_warnings);
}

Mesh_measure_node::Mesh_measure_node()
    : Mesh_value_node{"Mesh Measure"}
{
    make_input_pin (Geometry_pin_key::geometry,    "geometry");
    make_output_pin(Geometry_pin_key::float_value, "volume");
    make_output_pin(Geometry_pin_key::float_value, "area");
    make_output_pin(Geometry_pin_key::float_value, "size x");
    make_output_pin(Geometry_pin_key::float_value, "size y");
    make_output_pin(Geometry_pin_key::float_value, "size z");
    make_output_pin(Geometry_pin_key::bool_value,  "closed");
}

void Mesh_measure_node::evaluate(Geometry_graph& graph)
{
    pull_inputs();
    m_warnings.clear();
    m_problem.clear();

    float     volume{0.0f};
    float     area  {0.0f};
    glm::vec3 size  {0.0f};
    bool      closed{false};
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_input(0).get_geometry();
    if (geometry && (geometry->get_mesh().facets.nb() > 0)) {
        if (erhe::geometry::find_non_finite_vertex(geometry->get_mesh()) != GEO::NO_INDEX) {
            m_problem = "the mesh has a point that is not finite";
            m_warnings.push_back(m_problem);
        } else {
            const std::shared_ptr<const erhe::geometry::Mesh_report> report = graph.get_mesh_reports()->get(geometry);
            area   = static_cast<float>(report->area);
            size   = report->bounds_max - report->bounds_min;
            closed = report->closed;
            if (report->volume.has_value()) {
                volume = static_cast<float>(report->volume.value());
            } else {
                m_warnings.emplace_back("the mesh is not closed: it has no volume");
            }
        }
    }
    set_output(c_volume_slot, Geometry_payload{.value = volume});
    set_output(c_area_slot,   Geometry_payload{.value = area});
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        set_output(c_size_slot + static_cast<std::size_t>(axis), Geometry_payload{.value = size[axis]});
    }
    set_output(c_closed_slot, Geometry_payload{.value = closed});
}

void Mesh_measure_node::imgui()
{
    graph_input_row(get_input_pins()[0], "geometry");
    for (std::size_t slot = c_volume_slot; slot < c_closed_slot; ++slot) {
        graph_text_line();
        const std::string_view name = get_output_pins()[slot].get_name();
        ImGui::Text("%.*s = %.4f", static_cast<int>(name.size()), name.data(), static_cast<double>(get_output(slot).get_float()));
        graph_line_pin(get_output_pins()[slot]);
    }
    graph_text_line();
    ImGui::TextUnformatted(get_output(c_closed_slot).get_bool() ? "closed = true" : "closed = false");
    graph_line_pin(get_output_pins()[c_closed_slot]);
    show_warnings();
}

Mesh_clearance_node::Mesh_clearance_node()
    : Mesh_value_node{"Mesh Clearance"}
{
    make_input_pin (Geometry_pin_key::geometry,    "a");
    make_input_pin (Geometry_pin_key::geometry,    "b");
    make_output_pin(Geometry_pin_key::float_value, "distance");
    make_output_pin(Geometry_pin_key::bool_value,  "overlap");
}

void Mesh_clearance_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_warnings.clear();
    m_problem.clear();

    erhe::geometry::Mesh_clearance clearance;
    const std::shared_ptr<erhe::geometry::Geometry> a = get_input(0).get_geometry();
    const std::shared_ptr<erhe::geometry::Geometry> b = get_input(1).get_geometry();
    const bool has_a = a && (a->get_mesh().facets.nb() > 0);
    const bool has_b = b && (b->get_mesh().facets.nb() > 0);
    if (!has_a) {
        m_warnings.emplace_back("input a has no mesh");
    }
    if (!has_b) {
        m_warnings.emplace_back("input b has no mesh");
    }
    if (has_a && has_b) {
        try {
            erhe::geometry::Mesh_clearance_scratch scratch;
            if (!erhe::geometry::compute_mesh_clearance(*a, *b, scratch, clearance)) {
                m_warnings.emplace_back("a mesh has no face of three corners");
            }
        } catch (const erhe::geometry::Geogram_input_error& error) {
            m_problem = error.what();
            m_warnings.push_back(m_problem);
        }
    }
    set_output(c_distance_slot, Geometry_payload{.value = static_cast<float>(clearance.distance)});
    set_output(c_overlap_slot,  Geometry_payload{.value = clearance.overlap});
}

void Mesh_clearance_node::imgui()
{
    graph_input_row(get_input_pins()[0], "a");
    graph_input_row(get_input_pins()[1], "b");
    graph_text_line();
    ImGui::Text("distance = %.4f", static_cast<double>(get_output(c_distance_slot).get_float()));
    graph_line_pin(get_output_pins()[c_distance_slot]);
    graph_text_line();
    ImGui::TextUnformatted(get_output(c_overlap_slot).get_bool() ? "overlap = true" : "overlap = false");
    graph_line_pin(get_output_pins()[c_overlap_slot]);
    show_warnings();
}

}
