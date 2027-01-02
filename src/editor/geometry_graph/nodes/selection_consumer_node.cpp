#include "geometry_graph/nodes/selection_consumer_node.hpp"

#include "editor_log.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/preview_highlight.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/corner_frame.hpp"
#include <geogram/mesh/mesh.h>
#include "erhe_graph/pin.hpp"

#include <imgui/imgui.h>

#include <utility>

namespace editor {

using erhe::geometry::Selection_form;

auto make_mesh_copy(const erhe::geometry::Geometry& source, const char* const name) -> std::shared_ptr<erhe::geometry::Geometry>
{
    const std::shared_ptr<erhe::geometry::Geometry> copy = std::make_shared<erhe::geometry::Geometry>(name);
    copy->copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
    return copy;
}

void keep_shown_normals(const erhe::geometry::Geometry& source, const erhe::primitive::Normal_style normal_style, erhe::geometry::Geometry& result)
{
    for (const GEO::index_t facet : source.get_mesh().facets) {
        for (const GEO::index_t corner : source.get_mesh().facets.corners(facet)) {
            const GEO::vec3f normal = erhe::geometry::resolve_raw_corner_frame(source.get_mesh(), source.get_attributes(), facet, corner, normal_style).normal;
            if (GEO::length(normal) > 0.0f) {
                result.get_attributes().corner_normal.set(corner, normal);
            }
        }
    }
}

void finish_operation_geometry(erhe::geometry::Geometry& geometry)
{
    geometry.process({.flags = erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals});
}

Selection_consumer_node::Selection_consumer_node(const char* const label, const Selection_form form)
    : Mesh_value_node{label}
    , m_form         {form}
{
    make_input_pin (Geometry_pin_key::geometry,  "geometry");
    make_input_pin (Geometry_pin_key::selection, "selection", true);
    make_output_pin(Geometry_pin_key::geometry,  "geometry");
}

auto Selection_consumer_node::check_selection() const -> std::string
{
    const erhe::graph::Pin& pin = get_input_pins()[c_selection_input];
    if (!is_linked(pin) && (get_unlinked_selection() == Unlinked_selection::refused)) {
        return "The input selection has no link";
    }
    return check_selection_input(pin);
}

void Selection_consumer_node::refuse(std::string&& reason)
{
    m_problem = std::move(reason);
    m_warnings.push_back(m_problem);
    set_output(0, Geometry_payload{});
}

void Selection_consumer_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_warnings.clear();
    m_problem.clear();
    m_preview_elements.reset();
    m_taken_count = 0;
    m_total_count = 0;
    m_taken_facets.reset();
    m_notes.clear();
    for (std::string refusal : {check_selection(), check_values()}) {
        if (!refusal.empty()) {
            refuse(std::move(refusal));
            return;
        }
    }
    const std::shared_ptr<erhe::geometry::Geometry> source = get_input(c_geometry_input).get_geometry();
    if (!source) {
        set_output(0, Geometry_payload{});
        return;
    }
    const std::shared_ptr<const Taken_elements> taken = std::make_shared<Taken_elements>(take_elements(*source, m_warnings));
    m_taken_count      = taken->get_count();
    m_total_count      = taken->total_count;
    m_preview_elements = taken; // a run that builds no previews drops it right after this
    if (taken->is_empty() && (get_empty_selection() == Empty_selection::passes_input)) {
        set_output(0, get_input(c_geometry_input));
        return;
    }
    Made made;
    try {
        made = make(*source, *taken);
    } catch (const erhe::geometry::Geogram_input_error& error) {
        log_graph_editor->warn("{} node: {}", get_name(), error.what());
        made = Made{.refusal = error.what()};
    }
    if (!made.refusal.empty()) {
        refuse(std::move(made.refusal));
        return;
    }
    m_warnings.insert(m_warnings.end(), made.warnings.begin(), made.warnings.end());
    if (!made.geometry) {
        set_output(0, get_input(c_geometry_input));
        return;
    }
    m_taken_facets = std::move(made.taken_facets);
    m_notes        = std::move(made.notes);
    set_output(0, Geometry_payload{.value = made.geometry, .normal_style = made.normal_style});
}

auto Selection_consumer_node::take_elements(const erhe::geometry::Geometry& source, std::vector<std::string>& out_warnings) const -> Taken_elements
{
    if (!is_linked(get_input_pins()[c_selection_input]) && (get_unlinked_selection() == Unlinked_selection::none)) {
        const bool is_facets = m_form == erhe::geometry::Selection_form::facets;
        return Taken_elements{.form = m_form, .facets = {}, .edges = {}, .total_count = is_facets ? source.get_mesh().facets.nb() : source.get_mesh().edges.nb()};
    }
    return take_selected_elements(get_input(c_selection_input), source, m_form, out_warnings);
}

// Also in a run that builds the preview alone, of a graph that was hidden when the node was evaluated.
auto Selection_consumer_node::make_preview_payload() -> Geometry_payload
{
    const std::shared_ptr<erhe::geometry::Geometry> source = get_input(c_geometry_input).get_geometry();
    if (!m_preview_elements && source && check_selection().empty()) {
        std::vector<std::string> told_already;
        m_preview_elements = std::make_shared<Taken_elements>(take_elements(*source, told_already));
    }
    return Mesh_value_node::make_preview_payload();
}

auto Selection_consumer_node::make_preview_highlight() const -> Preview_highlight
{
    const std::shared_ptr<erhe::geometry::Geometry> source = get_input(c_geometry_input).get_geometry();
    // Everything in the color of the highlight would say nothing.
    if (!source || !m_preview_elements || m_preview_elements->is_empty() || !is_linked(get_input_pins()[c_selection_input])) {
        return {};
    }
    Preview_highlight highlight{.edge_geometry = source, .taken_count = m_preview_elements->get_count()};
    if (m_form == Selection_form::edges) {
        highlight.edges = m_preview_elements->edges;
    } else if (get_taken_faces() == Taken_faces::removed) {
        highlight.edges = get_outline_edges(*source, m_preview_elements->facets);
    } else {
        highlight.facets = m_taken_facets.has_value() ? m_taken_facets.value() : m_preview_elements->facets;
    }
    return highlight;
}

void Selection_consumer_node::take_evaluation_state(const Geometry_graph_node& from)
{
    Mesh_value_node::take_evaluation_state(from);
    const Selection_consumer_node& node = static_cast<const Selection_consumer_node&>(from);
    m_taken_count  = node.m_taken_count;
    m_total_count  = node.m_total_count;
    m_taken_facets = node.m_taken_facets;
    m_notes        = node.m_notes;
}

void Selection_consumer_node::imgui()
{
    const char* const       elements  = (m_form == Selection_form::facets) ? "faces" : "edges";
    const erhe::graph::Pin& selection = get_input_pins()[c_selection_input];
    graph_input_row(get_input_pins()[c_geometry_input], "geometry");
    graph_input_row(selection, is_linked(selection) ? "linked" : (get_unlinked_selection() == Unlinked_selection::all) ? "all" : "none");
    ImGui::SetItemTooltip("The %s the node works on", elements);
    parameters_imgui();
    graph_text_line();
    ImGui::Text("= %zu of %zu %s", m_taken_count, m_total_count, elements);
    for (const std::string& note : m_notes) {
        graph_wrapped_text(ImGui::GetStyleColorVec4(ImGuiCol_Text), note.c_str());
    }
    show_warnings();
}

} // namespace editor
