#include "geometry_graph/nodes/selection_consumer_nodes.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <memory>
#include <set>
#include <utility>

namespace editor {

using erhe::geometry::Geometry;
using erhe::geometry::Selection_form;
using erhe::geometry::operation::Bevel_offset_type;

namespace {

constexpr int         c_max_bevel_segments = 32; // the range of the mesh tool
constexpr const char* c_offset_types[]     = {"offset", "width"}; // Bevel_offset_type
constexpr const char* c_inset_modes[]      = {"region", "individual"};
constexpr float       c_length_drag_speed  = 0.002f;

// A choice of names in the JSON.
template <typename T>
void read_choice(Kit_field_reader& reader, const char* const key, const char* const (&names)[2], T& out)
{
    std::string name{names[static_cast<std::size_t>(out)]};
    reader.read_text(key, name);
    if (name == names[0]) {
        out = static_cast<T>(0);
    } else if (name == names[1]) {
        out = static_cast<T>(1);
    } else {
        reader.refuse(key, fmt::format("{} or {}", names[0], names[1]));
    }
}

// The new mesh of an operation keeps corner normals only where the surface stays.
void finish_geometry(Geometry& geometry)
{
    geometry.process({.flags = Geometry::process_flag_compute_smooth_vertex_normals});
}

} // anonymous namespace

Bevel_edges_node::Bevel_edges_node()
    : Selection_consumer_node{"Bevel Edges", Selection_form::edges}
{
    make_input_pin(Geometry_pin_key::float_value, "width");
    make_input_pin(Geometry_pin_key::int_value,   "segments");
    make_input_pin(Geometry_pin_key::float_value, "profile");
}

auto Bevel_edges_node::get_used() const -> Fields
{
    Fields used = m_fields;
    used.width    = get_input(c_first_own_input    ).get_float(m_fields.width);
    used.segments = get_input(c_first_own_input + 1).get_int  (m_fields.segments);
    used.profile  = get_input(c_first_own_input + 2).get_float(m_fields.profile);
    return used;
}

auto Bevel_edges_node::check_fields(const Fields& fields) -> std::string
{
    if (!std::isfinite(fields.width) || !std::isfinite(fields.profile)) {
        return fmt::format("The {} is not finite", std::isfinite(fields.width) ? "profile" : "width");
    }
    if (!(fields.width > 0.0f)) {
        return fmt::format("The width is {}; it takes more than 0", fields.width);
    }
    if ((fields.segments < 1) || (fields.segments > c_max_bevel_segments)) {
        return fmt::format("The segments are {}; they take 1 to {}", fields.segments, c_max_bevel_segments);
    }
    if ((fields.profile < 0.0f) || (fields.profile > 1.0f)) {
        return fmt::format("The profile is {}; it takes 0 to 1", fields.profile);
    }
    return {};
}

auto Bevel_edges_node::check_values() const -> std::string
{
    return check_fields(get_used());
}

auto Bevel_edges_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const Fields                                              used = get_used();
    const std::set<std::pair<GEO::index_t, GEO::index_t>>     edges{taken.edges.begin(), taken.edges.end()};
    const std::shared_ptr<Geometry>                           result = std::make_shared<Geometry>("bevel_edges");
    erhe::geometry::operation::Bevel_edges_result             report;
    erhe::geometry::operation::bevel_edges(
        source, *result, edges,
        {.offset_type = used.offset_type, .amount = used.width, .loop_slide = used.loop_slide, .segments = used.segments, .profile = used.profile},
        &report
    );
    Made made;
    if (report.beveled_edges < edges.size()) {
        made.warnings.push_back(fmt::format(
            "{} of {} selected edges are not bevelled: a bevel takes no edge at the boundary of the mesh or of more than two faces, and none at a vertex whose faces make no fan",
            edges.size() - report.beveled_edges, edges.size()
        ));
    }
    if (report.beveled_edges > 0) {
        finish_geometry(*result);
        made.geometry = result;
    }
    return made;
}

void Bevel_edges_node::parameters_imgui()
{
    const Fields used = get_used();
    bool is_changed = graph_input_row(get_input_pins()[c_first_own_input], "Width", m_fields.width, used.width, Graph_drag{.speed = c_length_drag_speed, .min_value = 0.001f, .max_value = 1000.0f});
    ImGui::SetItemTooltip("%s", "How far each new edge is from the bevelled one, or the width of the bevel face (see Width type)");
    is_changed = graph_input_row(get_input_pins()[c_first_own_input + 1], "Segments", m_fields.segments, used.segments, Graph_drag{.speed = 0.1f, .min_value = 1.0f, .max_value = static_cast<float>(c_max_bevel_segments)}) || is_changed;
    is_changed = graph_input_row(get_input_pins()[c_first_own_input + 2], "Profile", m_fields.profile, used.profile, Graph_drag{.speed = 0.005f, .min_value = 0.0f, .max_value = 1.0f}) || is_changed;
    ImGui::SetItemTooltip("%s", "With segments over 1: 0 a straight chamfer, 0.5 a quarter circle, 1 a square corner");
    graph_parameter_row("Width type");
    int offset_type = static_cast<int>(m_fields.offset_type);
    if (imgui_enum_combo("width_type", offset_type, c_offset_types, IM_ARRAYSIZE(c_offset_types), content_scale())) {
        m_fields.offset_type = static_cast<Bevel_offset_type>(offset_type);
        is_changed = true;
    }
    graph_parameter_row("Loop slide");
    is_changed = ImGui::Checkbox("##loop_slide", &m_fields.loop_slide) || is_changed;
    if (is_changed) {
        mark_dirty();
    }
}

void Bevel_edges_node::write_parameters(nlohmann::json& out) const
{
    out["width"]      = m_fields.width;
    out["segments"]   = m_fields.segments;
    out["profile"]    = m_fields.profile;
    out["width_type"] = c_offset_types[static_cast<std::size_t>(m_fields.offset_type)];
    out["loop_slide"] = m_fields.loop_slide;
}

auto Bevel_edges_node::read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string
{
    Fields           fields = io_fields;
    Kit_field_reader reader{in};
    reader.read_float("width",      fields.width);
    reader.read_int  ("segments",   fields.segments);
    reader.read_float("profile",    fields.profile);
    read_choice      (reader, "width_type", c_offset_types, fields.offset_type);
    reader.read_bool ("loop_slide", fields.loop_slide);
    std::string refusal = reader.finish();
    if (refusal.empty()) {
        refusal = check_fields(fields);
    }
    if (refusal.empty()) {
        io_fields = fields;
    }
    return refusal;
}

auto Bevel_edges_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Fields fields = m_fields;
    return read_fields(in, fields);
}

void Bevel_edges_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in, m_fields); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

Inset_faces_node::Inset_faces_node()
    : Selection_consumer_node{"Inset Faces", Selection_form::facets}
{
    make_input_pin(Geometry_pin_key::float_value, "thickness");
    make_input_pin(Geometry_pin_key::float_value, "depth");
}

auto Inset_faces_node::get_used() const -> Fields
{
    Fields used = m_fields;
    used.thickness = get_input(c_first_own_input    ).get_float(m_fields.thickness);
    used.depth     = get_input(c_first_own_input + 1).get_float(m_fields.depth);
    return used;
}

auto Inset_faces_node::check_fields(const Fields& fields) -> std::string
{
    if (!std::isfinite(fields.thickness) || !std::isfinite(fields.depth)) {
        return fmt::format("The {} is not finite", std::isfinite(fields.thickness) ? "depth" : "thickness");
    }
    if (fields.thickness < 0.0f) {
        return fmt::format("The thickness is {}; it takes 0 or more", fields.thickness);
    }
    if ((fields.thickness == 0.0f) && (fields.depth == 0.0f)) {
        return "The thickness and the depth are both 0, which makes rim faces without area";
    }
    return {};
}

auto Inset_faces_node::check_values() const -> std::string
{
    return check_fields(get_used());
}

auto Inset_faces_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const Fields                                  used = get_used();
    const std::set<GEO::index_t>                  facets{taken.facets.begin(), taken.facets.end()};
    const std::shared_ptr<Geometry>               result = std::make_shared<Geometry>("inset_faces");
    erhe::geometry::operation::Inset_faces_result report;
    erhe::geometry::operation::inset_faces(
        source, *result, facets,
        {
            .boundary        = used.boundary,
            .even_offset     = used.even_offset,
            .relative_offset = used.relative_offset,
            .edge_rail       = used.edge_rail,
            .thickness       = used.thickness,
            .depth           = used.depth,
            .outset          = used.outset,
            .individual      = (used.mode == Mode::individual)
        },
        &report
    );
    Made made;
    if (report.rim_facets.empty()) {
        made.warnings.emplace_back("The faces taken have no outline to inset, so nothing changes; take fewer faces or set the mode to individual");
        return made;
    }
    finish_geometry(*result);
    made.geometry = result;
    if (used.depth == 0.0f) {
        made.normal_style = get_input(c_geometry_input).normal_style; // the surface is the same
    }
    return made;
}

void Inset_faces_node::parameters_imgui()
{
    const Fields used = get_used();
    bool is_changed = graph_input_row(get_input_pins()[c_first_own_input], "Thickness", m_fields.thickness, used.thickness, Graph_drag{.speed = c_length_drag_speed, .min_value = 0.0f, .max_value = 1000.0f});
    ImGui::SetItemTooltip("%s", "The width of the rim");
    is_changed = graph_input_row(get_input_pins()[c_first_own_input + 1], "Depth", m_fields.depth, used.depth, Graph_drag{.speed = c_length_drag_speed, .min_value = -1000.0f, .max_value = 1000.0f}) || is_changed;
    ImGui::SetItemTooltip("%s", "How far the inset faces move along their normals; negative sinks them");
    graph_parameter_row("Mode");
    int mode = static_cast<int>(m_fields.mode);
    if (imgui_enum_combo("mode", mode, c_inset_modes, IM_ARRAYSIZE(c_inset_modes), content_scale())) {
        m_fields.mode = static_cast<Mode>(mode);
        is_changed = true;
    }
    ImGui::SetItemTooltip("%s", "region: one rim around the faces taken together\nindividual: a rim in each face");
    graph_parameter_row("Even offset");
    is_changed = ImGui::Checkbox("##even_offset", &m_fields.even_offset) || is_changed;
    graph_parameter_row("Relative offset");
    is_changed = ImGui::Checkbox("##relative_offset", &m_fields.relative_offset) || is_changed;
    ImGui::SetItemTooltip("%s", "The thickness is a share of the length of the edges");
    ImGui::BeginDisabled(m_fields.mode == Mode::individual);
    graph_parameter_row("Boundary");
    is_changed = ImGui::Checkbox("##boundary", &m_fields.boundary) || is_changed;
    ImGui::SetItemTooltip("%s", "Also inset the edges at the boundary of the mesh");
    graph_parameter_row("Edge rail");
    is_changed = ImGui::Checkbox("##edge_rail", &m_fields.edge_rail) || is_changed;
    graph_parameter_row("Outset");
    is_changed = ImGui::Checkbox("##outset", &m_fields.outset) || is_changed;
    ImGui::SetItemTooltip("%s", "The rim goes around the faces taken, into their neighbours");
    ImGui::EndDisabled();
    if (is_changed) {
        mark_dirty();
    }
}

void Inset_faces_node::write_parameters(nlohmann::json& out) const
{
    out["thickness"]       = m_fields.thickness;
    out["depth"]           = m_fields.depth;
    out["mode"]            = c_inset_modes[static_cast<std::size_t>(m_fields.mode)];
    out["even_offset"]     = m_fields.even_offset;
    out["relative_offset"] = m_fields.relative_offset;
    out["boundary"]        = m_fields.boundary;
    out["edge_rail"]       = m_fields.edge_rail;
    out["outset"]          = m_fields.outset;
}

auto Inset_faces_node::read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string
{
    Fields           fields = io_fields;
    Kit_field_reader reader{in};
    reader.read_float("thickness",       fields.thickness);
    reader.read_float("depth",           fields.depth);
    read_choice      (reader, "mode",    c_inset_modes, fields.mode);
    reader.read_bool ("even_offset",     fields.even_offset);
    reader.read_bool ("relative_offset", fields.relative_offset);
    reader.read_bool ("boundary",        fields.boundary);
    reader.read_bool ("edge_rail",       fields.edge_rail);
    reader.read_bool ("outset",          fields.outset);
    std::string refusal = reader.finish();
    if (refusal.empty()) {
        refusal = check_fields(fields);
    }
    if (refusal.empty()) {
        io_fields = fields;
    }
    return refusal;
}

auto Inset_faces_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Fields fields = m_fields;
    return read_fields(in, fields);
}

void Inset_faces_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in, m_fields); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

Delete_faces_node::Delete_faces_node()
    : Selection_consumer_node{"Delete Faces", Selection_form::facets}
{
}

auto Delete_faces_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    erhe::geometry::operation::Geometry_component_selection selection;
    selection.facets = {taken.facets.begin(), taken.facets.end()};
    const std::shared_ptr<Geometry> result = std::make_shared<Geometry>("delete_faces");
    erhe::geometry::operation::delete_components(source, *result, selection, erhe::geometry::Delete_context::faces);
    finish_geometry(*result);
    Made made{.geometry = result, .normal_style = get_input(c_geometry_input).normal_style}; // what is left has not moved
    if (result->get_mesh().facets.nb() == 0) {
        made.warnings.emplace_back("Every face is deleted: the mesh is empty");
    }
    return made;
}

void Delete_faces_node::write_parameters(nlohmann::json&) const
{
}

auto Delete_faces_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_field_reader reader{in};
    return reader.finish();
}

void Delete_faces_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = refuse_parameters(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

} // namespace editor
