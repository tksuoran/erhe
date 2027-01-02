#include "geometry_graph/nodes/selection_consumer_nodes.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"
#include "operations/amount_limit.hpp"

#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <geogram/mesh/mesh.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace editor {

using erhe::geometry::Geometry;
using erhe::geometry::Selection_form;
using erhe::geometry::operation::Bevel_between;
using erhe::geometry::operation::Bevel_corner;
using erhe::geometry::operation::Bevel_offset_type;
using erhe::geometry::operation::Bevel_overlap;
using erhe::geometry::operation::Extrude_cut_state;
using erhe::geometry::operation::Extrude_inward;
using erhe::geometry::operation::Extrude_mode;
using erhe::geometry::operation::Extrude_overlap;
using erhe::geometry::operation::Inset_overlap;
using erhe::geometry::operation::Limit_cause;

namespace {

constexpr int         c_max_bevel_segments = 32; // the range of the mesh tool
constexpr const char* c_offset_types[]     = {"offset", "width"}; // Bevel_offset_type
constexpr const char* c_corners[]          = {"sharp", "round"};  // Bevel_corner
constexpr float       c_max_bevel_spread   = 10.0f; // the range of the mesh tool
constexpr const char* c_inset_modes[]      = {"region", "individual"};
constexpr const char* c_extrude_modes[]    = {"region", "individual", "vector"}; // Extrude_mode
constexpr float       c_length_drag_speed  = 0.002f;
constexpr float       c_max_sharpness      = 100.0f; // the range of the mesh tool; more levels than any subdivision has

// A choice of names in the JSON.
template <typename T, std::size_t N>
void read_choice(Kit_field_reader& reader, const char* const key, const char* const (&names)[N], T& out)
{
    std::string name{names[static_cast<std::size_t>(out)]};
    reader.read_text(key, name);
    for (std::size_t i = 0; i < N; ++i) {
        if (name == names[i]) {
            out = static_cast<T>(i);
            return;
        }
    }
    reader.refuse(key, fmt::format("{} or {}", fmt::join(names, names + N - 1, ", "), names[N - 1]));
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
    if (!(fields.spread >= 0.0f) || !(fields.spread <= c_max_bevel_spread)) {
        return fmt::format("The spread is {}; it takes 0 to {}", fields.spread, c_max_bevel_spread);
    }
    return {};
}

auto Bevel_edges_node::check_values() const -> std::string
{
    return check_fields(get_used());
}

namespace {

[[nodiscard]] auto describe_limit(const Amount_limit& limit) -> std::string
{
    return fmt::format("The {} {:.4g} is limited to {}, where {}", limit.name, limit.asked, describe_room(limit), describe_limit_place(limit, " of the input"));
}

// Why a closed input gives no mesh.
[[nodiscard]] auto describe_not_closed(const Amount_limit& limit) -> std::string
{
    return fmt::format("The {} {:.4g} leaves a mesh that is not closed, and the input is closed", limit.name, limit.asked);
}

// The warning of an amount that the clamp ended at `used`: at the limit, or just short of it where the weld leaves no sound mesh.
[[nodiscard]] auto describe_limited(const Amount_limit& limit, const float used, const float room) -> std::string
{
    const bool is_short = std::abs(used) < (room * (1.0f - 1.0e-5f));
    return describe_limit(limit) + (is_short ? ": the faces stop just short of it" : "");
}

// Why bevel_edges() left edges out.
[[nodiscard]] auto describe_skipped_edges(const erhe::geometry::operation::Bevel_edges_result& report, const std::size_t edge_count) -> std::string
{
    const std::size_t        skipped_count = edge_count - report.beveled_edges;
    const std::size_t        known_count   = report.skipped_boundary_edges + report.skipped_crowded_edges + report.skipped_opposed_edges + report.skipped_fan_edges;
    std::vector<std::string> reasons;
    for (const auto& [count, reason] : {
        std::pair{report.skipped_boundary_edges, "at the boundary of the mesh"},
        std::pair{report.skipped_crowded_edges,  "of more than two faces"},
        std::pair{report.skipped_opposed_edges,  "between two faces that are turned opposite ways"},
        std::pair{report.skipped_fan_edges,      "at a vertex whose faces make no single fan"},
        std::pair{skipped_count - std::min(skipped_count, known_count), "no edges of the mesh"}
    }) {
        if (count > 0) {
            reasons.push_back(fmt::format("{} {}", count, reason));
        }
    }
    return fmt::format("{} of {} selected edges are not bevelled: {}", skipped_count, edge_count, fmt::join(reasons, ", "));
}

[[nodiscard]] auto is_closed(const Geometry& geometry) -> bool
{
    erhe::geometry::Mesh_report_scratch scratch;
    erhe::geometry::Mesh_report         report;
    erhe::geometry::compute_mesh_report(geometry, scratch, report);
    return report.closed;
}

} // anonymous namespace

auto Bevel_edges_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const Fields                                              used = get_used();
    const std::set<std::pair<GEO::index_t, GEO::index_t>>     edges{taken.edges.begin(), taken.edges.end()};
    const std::shared_ptr<Geometry>                           result = std::make_shared<Geometry>("bevel_edges");
    erhe::geometry::operation::Bevel_edges_result             report;
    erhe::geometry::operation::bevel_edges(
        source, *result, edges,
        {
            .offset_type = used.offset_type,
            .amount      = used.width,
            .loop_slide  = used.loop_slide,
            .segments    = used.segments,
            .profile     = used.profile,
            .overlap     = Bevel_overlap::clamp,
            .between     = Bevel_between::planar,
            .corner      = used.corner,
            .spread      = used.spread
        },
        &report
    );
    Made made;
    if (report.beveled_edges < edges.size()) {
        made.warnings.push_back(describe_skipped_edges(report, edges.size()));
    }
    if (report.beveled_edges == 0) {
        return made;
    }
    const bool         is_limited = report.amount_used < used.width;
    const Amount_limit limit{
        .name        = "width",
        .asked       = used.width,
        .limit       = is_limited ? report.amount_used : report.amount_limit, // where it stops, which can be short of the limit
        .cause       = report.limit_cause,
        .edge_length = report.limit_edge_length,
        .facet       = report.limit_facet
    };
    if (!is_closed(*result) && is_closed(source)) {
        made.refusal = describe_not_closed(limit);
        return made;
    }
    if (is_limited) {
        made.warnings.push_back(describe_limited(limit, report.amount_used, report.amount_limit));
    }
    finish_operation_geometry(*result);
    made.geometry = result;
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
    ImGui::SetItemTooltip("%s", "Where sides of different slope meet between two bevelled edges: one vertex on their edge,\nin place of a corner face that keeps the widths");
    graph_parameter_row("Corner");
    int corner = static_cast<int>(m_fields.corner);
    if (imgui_enum_combo("corner", corner, c_corners, IM_ARRAYSIZE(c_corners), content_scale())) {
        m_fields.corner = static_cast<Bevel_corner>(corner);
        is_changed = true;
    }
    ImGui::SetItemTooltip("%s", "Two bevelled edges that meet at a corner of a face: sharp joins them in a crease, round without one");
    if (m_fields.corner == Bevel_corner::round) {
        graph_parameter_row("Spread");
        is_changed = ImGui::DragFloat("##spread", &m_fields.spread, 0.01f, 0.0f, c_max_bevel_spread, "%.2f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
        ImGui::SetItemTooltip("%s", "How wide a round corner is, in widths of the bevel");
    }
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
    out["corner"]     = c_corners[static_cast<std::size_t>(m_fields.corner)];
    out["spread"]     = m_fields.spread;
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
    read_choice      (reader, "corner", c_corners, fields.corner);
    reader.read_float("spread",     fields.spread);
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

namespace {

// The vertices where the outline crosses a fold, and whether edge rail, which is off, would take them.
[[nodiscard]] auto describe_bent_vertices(const std::size_t bent_count, const std::size_t bent_with_rail_count, const bool edge_rail) -> std::string
{
    const std::string what = fmt::format(
        "The outline crosses a fold at {} {}: the faces bend there, or the rim is narrower than the thickness",
        bent_count, (bent_count == 1) ? "vertex" : "vertices"
    );
    if (edge_rail || (bent_with_rail_count >= bent_count)) {
        return what + ". Take the faces of one plane, or set the mode to individual";
    }
    if (bent_with_rail_count == 0) {
        return what + ". Turn edge rail on to keep them flat";
    }
    return fmt::format("{}. Edge rail keeps them flat at {} of these", what, bent_count - bent_with_rail_count);
}

// The rims that the depth turned over, with the thickness that keeps them right where one does.
[[nodiscard]] auto describe_turned_rims(const std::size_t turned_count, const float thickness_least, const float thickness_used) -> std::string
{
    const std::string what = fmt::format(
        "The depth turns {} rim {} over: the faces move past the inner edge of the rim",
        turned_count, (turned_count == 1) ? "face" : "faces"
    );
    if (std::isfinite(thickness_least) && (thickness_least > thickness_used)) {
        return fmt::format("{}. Set the thickness above {:.4g}, or the depth nearer to 0", what, thickness_least);
    }
    return what + ". Set the depth nearer to 0";
}

} // anonymous namespace

auto Inset_faces_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const Fields                                   used = get_used();
    const std::set<GEO::index_t>                   facets{taken.facets.begin(), taken.facets.end()};
    const std::shared_ptr<Geometry>                result = std::make_shared<Geometry>("inset_faces");
    const erhe::geometry::operation::Inset_faces_options options{
        .boundary        = used.boundary,
        .even_offset     = used.even_offset,
        .relative_offset = used.relative_offset,
        .edge_rail       = used.edge_rail,
        .thickness       = used.thickness,
        .depth           = used.depth,
        .outset          = used.outset,
        .individual      = (used.mode == Mode::individual),
        .overlap         = Inset_overlap::clamp
    };
    erhe::geometry::operation::Inset_faces_result  report;
    erhe::geometry::operation::inset_faces(source, *result, facets, options, &report);
    Made made;
    if (report.rim_facets.empty()) {
        made.warnings.emplace_back("The faces taken have no outline to inset, so nothing changes; take fewer faces or set the mode to individual");
        return made;
    }
    const bool         is_limited = report.thickness_used < used.thickness;
    const Amount_limit limit{
        .name        = "thickness",
        .asked       = used.thickness,
        .limit       = is_limited ? report.thickness_used : report.thickness_limit, // where it stops, which can be short of the limit
        .cause       = report.limit_cause,
        .edge_length = report.limit_edge_length,
        .facet       = report.limit_facet
    };
    if (!is_closed(*result) && is_closed(source)) {
        made.refusal = describe_not_closed(limit);
        return made;
    }
    if (is_limited) {
        made.warnings.push_back(describe_limited(limit, report.thickness_used, report.thickness_limit));
    }
    if ((report.bent_vertices > 0) && (report.thickness_used > 0.0f)) { // depth alone bends nothing
        made.warnings.push_back(describe_bent_vertices(report.bent_vertices, report.bent_vertices - report.bent_rail_vertices, used.edge_rail));
    }
    if (report.turned_rims > 0) {
        made.warnings.push_back(describe_turned_rims(report.turned_rims, report.thickness_least, report.thickness_used));
    }
    finish_operation_geometry(*result);
    made.geometry = result;
    if (used.depth == 0.0f) {
        made.normal_style = get_input(c_geometry_input).normal_style; // the surface is the same
    }
    if (!std::ranges::equal(report.inset_facets, facets)) {
        made.taken_facets = report.inset_facets; // a weld at the limit renumbers the facets
    }
    return made;
}

void Inset_faces_node::parameters_imgui()
{
    const Fields used = get_used();
    bool is_changed = graph_input_row(get_input_pins()[c_first_own_input], "Thickness", m_fields.thickness, used.thickness, Graph_drag{.speed = c_length_drag_speed, .min_value = 0.0f, .max_value = 1000.0f});
    ImGui::SetItemTooltip("%s", "The width of the rim: how far the outline of the faces moves inward.\nMore than the faces have room for is limited, with a warning that names the most there is room for");
    is_changed = graph_input_row(get_input_pins()[c_first_own_input + 1], "Depth", m_fields.depth, used.depth, Graph_drag{.speed = c_length_drag_speed, .min_value = -1000.0f, .max_value = 1000.0f}) || is_changed;
    ImGui::SetItemTooltip("%s", "How far the faces inside the rim move along their normals: negative sinks them, and the rim becomes a slope.\nWith outset the faces taken move, and the rim around them slopes");
    graph_parameter_row("Mode");
    int mode = static_cast<int>(m_fields.mode);
    if (imgui_enum_combo("mode", mode, c_inset_modes, IM_ARRAYSIZE(c_inset_modes), content_scale())) {
        m_fields.mode = static_cast<Mode>(mode);
        is_changed = true;
    }
    ImGui::SetItemTooltip("%s", "region: one rim around the faces taken together\nindividual: a rim in each flat face, also where two of them meet.\nA flat face is one face, however it is divided into triangles or quads");
    graph_parameter_row("Even offset");
    is_changed = ImGui::Checkbox("##even_offset", &m_fields.even_offset) || is_changed;
    ImGui::SetItemTooltip("%s", "On: the rim has the thickness along every edge, at corners of any angle.\nOff: every corner moves by the thickness, so the rim is narrower at sharp corners");
    graph_parameter_row("Relative offset");
    is_changed = ImGui::Checkbox("##relative_offset", &m_fields.relative_offset) || is_changed;
    ImGui::SetItemTooltip("%s", "The thickness is a share of the length of the outline edges at each corner,\nso the rim is wider where the edges are longer");
    ImGui::BeginDisabled(m_fields.mode == Mode::individual);
    graph_parameter_row("Boundary");
    is_changed = ImGui::Checkbox("##boundary", &m_fields.boundary) || is_changed;
    ImGui::SetItemTooltip("%s", "On: the open edges of the mesh get a rim too.\nOff: the faces stay flush with an open edge");
    graph_parameter_row("Edge rail");
    is_changed = ImGui::Checkbox("##edge_rail", &m_fields.edge_rail) || is_changed;
    ImGui::SetItemTooltip("%s", "Where the faces taken go around a sharp edge of the mesh, the corner of the rim slides along that edge,\nand every face stays flat. Off: it moves between the two faces, and they bend");
    graph_parameter_row("Outset");
    is_changed = ImGui::Checkbox("##outset", &m_fields.outset) || is_changed;
    ImGui::SetItemTooltip("%s", "The rim goes around the faces taken, into their neighbours, and the faces taken stay as they are.\nThe thickness is limited by the room of the neighbours");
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
    finish_operation_geometry(*result);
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

Extrude_faces_node::Extrude_faces_node()
    : Selection_consumer_node{"Extrude Faces", Selection_form::facets}
{
    make_input_pin(Geometry_pin_key::float_value, "distance");
    make_input_pin(Geometry_pin_key::vec3_value,  "direction");
}

auto Extrude_faces_node::get_used() const -> Fields
{
    Fields used = m_fields;
    used.distance  = get_input(c_first_own_input    ).get_float(m_fields.distance);
    used.direction = get_input(c_first_own_input + 1).get_vec3 (m_fields.direction);
    return used;
}

auto Extrude_faces_node::check_fields(const Fields& fields) -> std::string
{
    if (!std::isfinite(fields.distance)) {
        return "The distance is not finite";
    }
    if (fields.distance == 0.0f) {
        return "The distance is 0, which makes side faces without area";
    }
    if (fields.mode != Extrude_mode::vector) {
        return {};
    }
    const float length = glm::length(fields.direction);
    if (!std::isfinite(length)) {
        return "The direction is not finite";
    }
    return (length > 0.0f) ? std::string{} : std::string{"The direction is 0, 0, 0, which is no direction"};
}

auto Extrude_faces_node::check_values() const -> std::string
{
    return check_fields(get_used());
}

namespace {

// The walls that no distance makes right; region_count is what the mode region would leave of them, where the mode is individual.
[[nodiscard]] auto describe_turned_walls(const std::size_t count, const std::optional<std::size_t> region_count) -> std::string
{
    const std::string what = editor::describe_turned_walls(count);
    if (!region_count.has_value() || (region_count.value() >= count)) {
        return what + ". Inset the faces first";
    }
    if (region_count.value() == 0) {
        return what + ". Set the mode to region, or inset the faces first";
    }
    return fmt::format("{}. Inset the faces first; the mode region leaves {} of them", what, region_count.value());
}

[[nodiscard]] auto count_turned_walls_of_region(const Geometry& source, const std::set<GEO::index_t>& facets, const float distance) -> std::size_t
{
    Geometry                                        scratch{"extrude_faces"};
    erhe::geometry::operation::Extrude_faces_result report;
    erhe::geometry::operation::extrude_faces(source, scratch, facets, {.mode = Extrude_mode::region, .distance = distance}, &report);
    return report.turned_wall_count;
}

// The facets of the result that the facets taken are now.
[[nodiscard]] auto get_taken_now(const erhe::geometry::operation::Extrude_faces_result& report, const std::set<GEO::index_t>& taken) -> std::vector<GEO::index_t>
{
    std::vector<GEO::index_t> now;
    for (GEO::index_t facet = 0, end = static_cast<GEO::index_t>(report.facet_sources.size()); facet < end; ++facet) {
        if (!std::ranges::binary_search(report.wall_facets, facet) && taken.contains(report.facet_sources[facet])) {
            now.push_back(facet);
        }
    }
    return now;
}

// The facets that come from the source show the normals they showed there; a weld at the limit renumbers their corners.
void keep_shown_normals_of_sources(
    const Geometry&                                        source,
    const erhe::primitive::Normal_style                    normal_style,
    const erhe::geometry::operation::Extrude_faces_result& report,
    Geometry&                                              result
)
{
    for (GEO::index_t corner = 0, end = static_cast<GEO::index_t>(report.corner_sources.size()); corner < end; ++corner) {
        const GEO::index_t source_corner = report.corner_sources[corner];
        if (source_corner == GEO::NO_INDEX) {
            continue;
        }
        const GEO::vec3f normal = erhe::geometry::resolve_raw_corner_frame(source.get_mesh(), source.get_attributes(), source.get_corner_facet(source_corner), source_corner, normal_style).normal;
        if (GEO::length(normal) > 0.0f) {
            result.get_attributes().corner_normal.set(corner, normal);
        }
    }
}

// The corners that a cut made have a blend of the normals of their facet: of length 1 again.
void normalize_normals_of_new_corners(const erhe::geometry::operation::Extrude_faces_result& report, Geometry& result)
{
    for (GEO::index_t corner = 0, end = static_cast<GEO::index_t>(report.corner_sources.size()); corner < end; ++corner) {
        const std::optional<GEO::vec3f> normal = result.get_attributes().corner_normal.try_get(corner);
        if ((report.corner_sources[corner] == GEO::NO_INDEX) && normal.has_value() && (GEO::length(normal.value()) > 0.0f)) {
            result.get_attributes().corner_normal.set(corner, GEO::normalize(normal.value()));
        }
    }
}

// Where the first face that moves in leaves the solid.
[[nodiscard]] auto describe_cut_reach(const erhe::geometry::operation::Extrude_faces_result& report) -> std::string
{
    const bool is_open = !(std::abs(report.distance_used) < report.reach);
    return fmt::format("Opens through face {} of the input {} {:.4g}", report.reach_facet, is_open ? "at" : "from", report.reach) + (is_open ? "" : " on");
}

} // anonymous namespace

auto describe_cut_fallback(const Extrude_cut_state state, const GEO::index_t facet) -> std::string
{
    const std::string place = (facet != GEO::NO_INDEX) ? fmt::format(" near face {} of the input", facet) : std::string{};
    const char* const walls = "the faces are extruded with side faces";
    switch (state) {
        case Extrude_cut_state::open_source:
            return fmt::format("Cut needs a closed mesh, and this one has an open edge or an edge of more than two faces{}: {}. Close the mesh first; Mesh Report counts such edges", place, walls);
        case Extrude_cut_state::inside_out_source:
            return fmt::format("Cut finds no solid behind the faces{}: they face into the mesh, or the mesh is inside out. So {}. Reverse turns the faces of a mesh", place, walls);
        case Extrude_cut_state::crossing_source:
            return fmt::format("Cut needs a solid whose faces do not go through each other or lie on each other, and these do{}: {}. Unite the parts with a Mesh Boolean first", place, walls);
        case Extrude_cut_state::crossing_sweep:
            return fmt::format("The way of the faces into the solid goes through itself{}: the faces fold, or their side faces twist. So {}. Take a shorter distance, or faces of one plane", place, walls);
        case Extrude_cut_state::too_many_volumes:
            return fmt::format("Cut takes up to 31 pits that overlap each other, and these are more: {}. Take a part of the faces here and the rest in a second node", walls);
        case Extrude_cut_state::unsound:
            return fmt::format("Cut left faces that lie on each other{}: {}. A distance a little shorter or longer can help", place, walls);
        case Extrude_cut_state::nothing_left:
            return fmt::format("Cut would take the whole solid: {}. Take a shorter distance", walls);
        case Extrude_cut_state::none:
        case Extrude_cut_state::cut:
            break;
    }
    return {};
}

auto Extrude_faces_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const Fields                    used      = get_used();
    const glm::vec3                 direction = (used.mode == Extrude_mode::vector) ? glm::normalize(used.direction) : glm::vec3{0.0f};
    const std::set<GEO::index_t>    facets{taken.facets.begin(), taken.facets.end()};
    const std::shared_ptr<Geometry> result    = std::make_shared<Geometry>("extrude_faces");
    const erhe::primitive::Normal_style normal_style = get_input(c_geometry_input).normal_style;
    // A cut blends the corner normals at the corners it makes: the source has the normals it shows as these.
    std::optional<Geometry> shown;
    if (used.cut) {
        shown.emplace("extrude_faces");
        shown->copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
        keep_shown_normals(source, normal_style, shown.value());
    }
    erhe::geometry::operation::Extrude_faces_result report;
    erhe::geometry::operation::extrude_faces(
        used.cut ? shown.value() : source, *result, facets,
        {
            .mode      = used.mode,
            .distance  = used.distance,
            .direction = GEO::vec3f{direction.x, direction.y, direction.z},
            .overlap   = Extrude_overlap::clamp,
            .inward    = used.cut ? Extrude_inward::cut : Extrude_inward::walls
        },
        &report
    );
    const bool is_cut = report.cut_state == Extrude_cut_state::cut;
    Made made;
    if (report.along_facet_count == facets.size()) {
        made.refusal = "Every face taken lies along the direction, so none of them can move. Take another direction";
        return made;
    }
    const bool         is_reach   = report.limit_cause == Limit_cause::reach;
    const bool         is_limited = std::abs(report.distance_used) < std::abs(used.distance);
    const Amount_limit limit{
        .name        = "distance",
        .asked       = used.distance,
        .limit       = is_limited ? std::abs(report.distance_used) : report.distance_limit, // where it stops, which can be short of the limit
        .cause       = report.limit_cause,
        .edge_length = report.limit_edge_length,
        .facet       = report.limit_facet
    };
    if (!is_closed(*result) && is_closed(source)) {
        made.refusal = describe_not_closed(limit);
        return made;
    }
    std::vector<GEO::index_t> taken_now = get_taken_now(report, facets);
    keep_shown_normals_of_sources(source, normal_style, report, *result);
    if (is_cut) {
        normalize_normals_of_new_corners(report, *result);
        if (report.reach_facet != GEO::NO_INDEX) {
            made.notes.push_back(describe_cut_reach(report));
        }
    } else if (report.cut_state != Extrude_cut_state::none) {
        made.warnings.push_back(describe_cut_fallback(report.cut_state, report.cut_facet));
    }
    finish_operation_geometry(*result);
    if (is_limited) {
        // At the room the faces that meet are joined where that leaves a sound mesh, else they stop short as at a reach.
        made.warnings.push_back(is_reach
            ? (describe_limit(limit) + ": the faces stop just short of it" + (used.cut ? "" : ". Turn cut on for a hole through the solid"))
            : describe_limited(limit, report.distance_used, report.distance_limit));
    }
    if ((report.turned_wall_count > 0) && !is_cut) {
        made.warnings.push_back(describe_turned_walls(
            report.turned_wall_count,
            (used.mode == Extrude_mode::individual) ? std::optional<std::size_t>{count_turned_walls_of_region(source, facets, used.distance)} : std::nullopt
        ));
    }
    if (report.along_facet_count > 0) {
        made.warnings.push_back(fmt::format("{} of the {} faces taken lie along the direction and stay where they are", report.along_facet_count, facets.size()));
    }
    if (report.limited_vertex_count > 0) {
        made.warnings.push_back(fmt::format(
            "{} {} held at 1000 distances at a fold of under 0.12 degrees, short of the planes of the faces there",
            report.limited_vertex_count, (report.limited_vertex_count == 1) ? "vertex is" : "vertices are"
        ));
    }
    if (report.unmoved_vertex_count > 0) {
        made.warnings.push_back(fmt::format(
            "{} in place: the normals of the faces taken there cancel each other or are none",
            (report.unmoved_vertex_count == 1) ? std::string{"1 vertex stays"} : fmt::format("{} vertices stay", report.unmoved_vertex_count)
        ));
    }
    made.geometry     = result;
    made.normal_style = erhe::primitive::Normal_style::corner_normals;
    if (!std::ranges::equal(taken_now, facets)) {
        made.taken_facets = std::move(taken_now);
    }
    return made;
}

void Extrude_faces_node::parameters_imgui()
{
    const Fields used = get_used();
    bool is_changed = graph_input_row(get_input_pins()[c_first_own_input], "Distance", m_fields.distance, used.distance, Graph_drag{.speed = c_length_drag_speed, .min_value = -1000.0f, .max_value = 1000.0f});
    ImGui::SetItemTooltip("%s", "How far the faces move: above 0 out of the solid, below 0 into it.\nMore than there is room for is limited, with a warning that names the most there is room for:\nfaces that move together use each other up, and a sunk face stops just short of the far side, unless cut is on");
    graph_parameter_row("Mode");
    int mode = static_cast<int>(m_fields.mode);
    if (imgui_enum_combo("mode", mode, c_extrude_modes, IM_ARRAYSIZE(c_extrude_modes), content_scale())) {
        m_fields.mode = static_cast<Extrude_mode>(mode);
        is_changed = true;
    }
    ImGui::SetItemTooltip("%s", "region: along the normals; the faces taken stay joined, and each keeps the distance from where it was\nindividual: each flat face by itself along its normal.\nA flat face is one face, however it is divided into triangles or quads\nvector: all along the direction, joined as in region; a face that lies along the direction stays");
    const erhe::graph::Pin& direction = get_input_pins()[c_first_own_input + 1];
    is_changed = graph_input_row(direction, &m_fields.direction.x, direction.get_links().empty() ? nullptr : &used.direction.x, 3) || is_changed;
    ImGui::SetItemTooltip("%s", "Where the faces go in the mode vector. Its length does not matter: the distance is how far they move.\nThe other modes do not use it");
    graph_parameter_row("Cut");
    is_changed = ImGui::Checkbox("##cut", &m_fields.cut) || is_changed;
    ImGui::SetItemTooltip("%s", "On: faces that move into the solid take away what they pass through.\nA face sunk past the far side leaves a hole, a pocket that meets another opens into it,\nand a whole top sunk leaves a lower solid. Needs a closed mesh, and takes about ten times as long.\nOff: the faces get side faces and stop just short of what they reach");
    if (is_changed) {
        mark_dirty();
    }
}

void Extrude_faces_node::write_parameters(nlohmann::json& out) const
{
    out["distance"] = m_fields.distance;
    out["mode"]     = c_extrude_modes[static_cast<std::size_t>(m_fields.mode)];
    write_vec3(out, "direction", m_fields.direction);
    out["cut"] = m_fields.cut;
}

auto Extrude_faces_node::read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string
{
    Fields           fields = io_fields;
    Kit_field_reader reader{in};
    reader.read_float("distance",  fields.distance);
    read_choice      (reader, "mode", c_extrude_modes, fields.mode);
    reader.read_vec3 ("direction", fields.direction);
    reader.read_bool ("cut",       fields.cut);
    std::string refusal = reader.finish();
    if (refusal.empty()) {
        refusal = check_fields(fields);
    }
    if (refusal.empty()) {
        io_fields = fields;
    }
    return refusal;
}

auto Extrude_faces_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Fields fields = m_fields;
    return read_fields(in, fields);
}

void Extrude_faces_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in, m_fields); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

Set_material_node::Set_material_node()
    : Selection_consumer_node{"Set Material", Selection_form::facets}
{
    make_input_pin(Geometry_pin_key::int_value, "slot");
}

auto Set_material_node::get_used() const -> int
{
    return get_input(c_first_own_input).get_int(m_slot);
}

auto Set_material_node::check_values() const -> std::string
{
    const int slot = get_used();
    return ((slot < 0) || (slot > c_last_kit_part_slot)) ? fmt::format("The slot is {}; it takes 0 to {}", slot, c_last_kit_part_slot) : std::string{};
}

auto Set_material_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const std::shared_ptr<Geometry> result = make_mesh_copy(source, "set_material");
    set_kit_facet_slots(result->get_mesh(), taken.facets, static_cast<uint32_t>(get_used()));
    process_for_graph(*result);
    return Made{.geometry = result, .normal_style = get_input(c_geometry_input).normal_style}; // the surface is the same
}

void Set_material_node::parameters_imgui()
{
    if (graph_input_row(get_input_pins()[c_first_own_input], "Slot", m_slot, get_used(), Graph_drag{.speed = 0.05f, .min_value = 0.0f, .max_value = static_cast<float>(c_last_kit_part_slot)})) {
        mark_dirty();
    }
    ImGui::SetItemTooltip(
        "%s", "The index of a material slot of a level kit shape. Geometry Part reads it with Slots: Of facets.\nThe Output node gives the whole mesh its one material"
    );
}

void Set_material_node::write_parameters(nlohmann::json& out) const
{
    out["slot"] = m_slot;
}

auto Set_material_node::read_slot(const nlohmann::json& in, int& io_slot) -> std::string
{
    Kit_field_reader reader{in};
    reader.read_int_in("slot", 0, c_last_kit_part_slot, io_slot);
    return reader.finish();
}

auto Set_material_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    int slot = m_slot;
    return read_slot(in, slot);
}

void Set_material_node::read_parameters(const nlohmann::json& in)
{
    int slot = m_slot;
    if (const std::string refusal = read_slot(in, slot); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    m_slot = slot;
    mark_dirty();
}

Set_crease_node::Set_crease_node()
    : Selection_consumer_node{"Set Crease", Selection_form::edges}
{
    make_input_pin(Geometry_pin_key::float_value, "sharpness");
}

auto Set_crease_node::get_used() const -> float
{
    return get_input(c_first_own_input).get_float(m_sharpness);
}

namespace {

[[nodiscard]] auto check_sharpness(const float sharpness) -> std::string
{
    if (!std::isfinite(sharpness)) {
        return "The sharpness is not finite";
    }
    return ((sharpness < 0.0f) || (sharpness > c_max_sharpness)) ? fmt::format("The sharpness is {}; it takes 0 to {}", sharpness, c_max_sharpness) : std::string{};
}

} // anonymous namespace

auto Set_crease_node::check_values() const -> std::string
{
    return check_sharpness(get_used());
}

auto Set_crease_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const float                     sharpness = get_used();
    const std::shared_ptr<Geometry> result    = make_mesh_copy(source, "set_crease");
    process_for_graph(*result);
    for (const auto& [a, b] : taken.edges) {
        if (sharpness > 0.0f) {
            result->set_edge_sharpness(a, b, sharpness);
        } else {
            result->clear_edge_sharpness(a, b);
        }
    }
    return Made{.geometry = result, .normal_style = get_input(c_geometry_input).normal_style}; // the surface is the same
}

void Set_crease_node::parameters_imgui()
{
    if (graph_input_row(get_input_pins()[c_first_own_input], "Sharpness", m_sharpness, get_used(), Graph_drag{.speed = 0.02f, .min_value = 0.0f, .max_value = c_max_sharpness})) {
        mark_dirty();
    }
    ImGui::SetItemTooltip("%s", "How many steps of a Catmull-Clark subdivision keep the edges sharp; a fraction blends. 0 takes the crease away");
}

void Set_crease_node::write_parameters(nlohmann::json& out) const
{
    out["sharpness"] = m_sharpness;
}

auto Set_crease_node::read_sharpness(const nlohmann::json& in, float& io_sharpness) -> std::string
{
    Kit_field_reader reader{in};
    reader.read_float("sharpness", io_sharpness);
    const std::string refusal = reader.finish();
    return refusal.empty() ? check_sharpness(io_sharpness) : refusal;
}

auto Set_crease_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    float sharpness = m_sharpness;
    return read_sharpness(in, sharpness);
}

void Set_crease_node::read_parameters(const nlohmann::json& in)
{
    float sharpness = m_sharpness;
    if (const std::string refusal = read_sharpness(in, sharpness); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    m_sharpness = sharpness;
    mark_dirty();
}

} // namespace editor
