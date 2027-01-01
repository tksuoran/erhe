#include "geometry_graph/nodes/selection_consumer_nodes.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"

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
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace editor {

using erhe::geometry::Geometry;
using erhe::geometry::Selection_form;
using erhe::geometry::operation::Bevel_between;
using erhe::geometry::operation::Bevel_limit_cause;
using erhe::geometry::operation::Bevel_offset_type;
using erhe::geometry::operation::Bevel_overlap;
using erhe::geometry::operation::Extrude_mode;

namespace {

constexpr int         c_max_bevel_segments = 32; // the range of the mesh tool
constexpr const char* c_offset_types[]     = {"offset", "width"}; // Bevel_offset_type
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
    return {};
}

auto Bevel_edges_node::check_values() const -> std::string
{
    return check_fields(get_used());
}

namespace {

// Down to four digits, so that the width a warning names is one with room.
[[nodiscard]] auto describe_room(const float limit) -> std::string
{
    const double step = std::pow(10.0, std::floor(std::log10(static_cast<double>(limit))) - 3.0);
    return fmt::format("{:.4g}", std::floor(static_cast<double>(limit) / step) * step);
}

[[nodiscard]] auto describe_limit(const erhe::geometry::operation::Bevel_edges_result& report, const float width) -> std::string
{
    const std::string place = (report.limit_cause == Bevel_limit_cause::edge)
        ? fmt::format("an edge {:.4g} long is used up", report.limit_edge_length)
        : fmt::format("face {} of the input has no room left", report.limit_facet);
    return fmt::format("The width {:.4g} is limited to {}, where {}", width, describe_room(report.amount_limit), place);
}

// Why bevel_edges() left edges out: what is wrong at the edge itself, else at one of its ends.
[[nodiscard]] auto describe_skipped_edges(const GEO::Mesh& mesh, const std::set<std::pair<GEO::index_t, GEO::index_t>>& edges, const std::size_t beveled_count) -> std::string
{
    class Uses
    {
    public:
        std::size_t forward {0};
        std::size_t backward{0};
    };
    std::map<std::pair<GEO::index_t, GEO::index_t>, Uses> uses;
    for (const std::pair<GEO::index_t, GEO::index_t>& edge : edges) {
        uses.emplace(std::minmax(edge.first, edge.second), Uses{});
    }
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t corner_count = mesh.facets.nb_corners(facet);
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const GEO::index_t from = mesh.facets.vertex(facet, i);
            const GEO::index_t to   = mesh.facets.vertex(facet, (i + 1) % corner_count);
            const auto         use  = uses.find(std::minmax(from, to));
            if (use != uses.end()) {
                ++((from < to) ? use->second.forward : use->second.backward);
            }
        }
    }
    std::size_t boundary_count = 0;
    std::size_t crowded_count  = 0;
    std::size_t opposed_count  = 0;
    for (const auto& [edge, use] : uses) {
        const std::size_t face_count = use.forward + use.backward;
        boundary_count += (face_count == 1) ? 1 : 0;
        crowded_count  += (face_count > 2) ? 1 : 0;
        opposed_count  += ((face_count == 2) && (use.forward != use.backward)) ? 1 : 0;
    }
    const std::size_t        skipped_count = edges.size() - beveled_count;
    const std::size_t        fan_count     = skipped_count - (boundary_count + crowded_count + opposed_count);
    std::vector<std::string> reasons;
    for (const auto& [count, reason] : {
        std::pair{boundary_count, "at the boundary of the mesh"},
        std::pair{crowded_count,  "of more than two faces"},
        std::pair{opposed_count,  "between two faces that are turned opposite ways"},
        std::pair{fan_count,      "at a vertex whose faces make no single fan"}
    }) {
        if (count > 0) {
            reasons.push_back(fmt::format("{} {}", count, reason));
        }
    }
    return fmt::format("{} of {} selected edges are not bevelled: {}", skipped_count, edges.size(), fmt::join(reasons, ", "));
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
            .between     = Bevel_between::planar
        },
        &report
    );
    Made made;
    if (report.beveled_edges < edges.size()) {
        made.warnings.push_back(describe_skipped_edges(source.get_mesh(), edges, report.beveled_edges));
    }
    if (report.beveled_edges == 0) {
        return made;
    }
    const bool is_limited = report.amount_used < used.width;
    if (!is_closed(*result) && is_closed(source)) {
        made.refusal = is_limited
            ? fmt::format("The width {:.4g} is too much: at {}, the most there is room for, no closed mesh is left. Take less", used.width, describe_room(report.amount_limit))
            : fmt::format("The width {:.4g} leaves a mesh that is not closed, and the input is closed", used.width);
        return made;
    }
    if (is_limited) {
        made.warnings.push_back(describe_limit(report, used.width));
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
    finish_operation_geometry(*result);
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

auto Extrude_faces_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const Fields                                    used      = get_used();
    const glm::vec3                                 direction = (used.mode == Extrude_mode::vector) ? glm::normalize(used.direction) : glm::vec3{0.0f};
    const std::shared_ptr<Geometry>                 result    = std::make_shared<Geometry>("extrude_faces");
    erhe::geometry::operation::Extrude_faces_result report;
    erhe::geometry::operation::extrude_faces(
        source, *result, {taken.facets.begin(), taken.facets.end()},
        {.mode = used.mode, .distance = used.distance, .direction = GEO::vec3f{direction.x, direction.y, direction.z}},
        &report
    );
    keep_shown_normals(source, get_input(c_geometry_input).normal_style, *result);
    finish_operation_geometry(*result);
    Made made{.geometry = result, .normal_style = erhe::primitive::Normal_style::corner_normals};
    if (report.unmoved_vertex_count > 0) {
        made.warnings.push_back(fmt::format("{} vertices stay in place: the normals of the faces taken there cancel each other or are none", report.unmoved_vertex_count));
    }
    return made;
}

void Extrude_faces_node::parameters_imgui()
{
    const Fields used = get_used();
    bool is_changed = graph_input_row(get_input_pins()[c_first_own_input], "Distance", m_fields.distance, used.distance, Graph_drag{.speed = c_length_drag_speed, .min_value = -1000.0f, .max_value = 1000.0f});
    ImGui::SetItemTooltip("%s", "How far the faces move; negative sinks them");
    graph_parameter_row("Mode");
    int mode = static_cast<int>(m_fields.mode);
    if (imgui_enum_combo("mode", mode, c_extrude_modes, IM_ARRAYSIZE(c_extrude_modes), content_scale())) {
        m_fields.mode = static_cast<Extrude_mode>(mode);
        is_changed = true;
    }
    ImGui::SetItemTooltip("%s", "region: along the normals, the faces taken stay together\nindividual: each face by itself along its normal\nvector: along the direction, the faces taken stay together");
    const erhe::graph::Pin& direction = get_input_pins()[c_first_own_input + 1];
    is_changed = graph_input_row(direction, &m_fields.direction.x, direction.get_links().empty() ? nullptr : &used.direction.x, 3) || is_changed;
    ImGui::SetItemTooltip("%s", "Where the faces go in the mode vector, of any length; the other modes do not use it");
    if (is_changed) {
        mark_dirty();
    }
}

void Extrude_faces_node::write_parameters(nlohmann::json& out) const
{
    out["distance"] = m_fields.distance;
    out["mode"]     = c_extrude_modes[static_cast<std::size_t>(m_fields.mode)];
    write_vec3(out, "direction", m_fields.direction);
}

auto Extrude_faces_node::read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string
{
    Fields           fields = io_fields;
    Kit_field_reader reader{in};
    reader.read_float("distance",  fields.distance);
    read_choice      (reader, "mode", c_extrude_modes, fields.mode);
    reader.read_vec3 ("direction", fields.direction);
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
