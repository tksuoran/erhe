#include "geometry_graph/nodes/modifier_nodes.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/mirror.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstddef>
#include <memory>
#include <set>
#include <string_view>
#include <utility>

namespace editor {

using erhe::geometry::Geometry;
using erhe::geometry::Selection_form;
using erhe::geometry::operation::Mirror_original;
using erhe::geometry::operation::Shell_side;

namespace {

constexpr const char* c_shell_sides[]    = {"inward", "outward", "both"}; // Shell_side
constexpr float       c_length_drag_speed = 0.002f;
constexpr float       c_max_miter_limit   = 100.0f;

constexpr std::size_t c_mirror_geometry_input = 0;
constexpr std::size_t c_mirror_point_input    = 1;
constexpr std::size_t c_mirror_normal_input   = 2;

[[nodiscard]] auto is_finite(const glm::vec3& v) -> bool
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // anonymous namespace

Shell_node::Shell_node()
    : Selection_consumer_node{"Shell", Selection_form::facets}
{
    make_input_pin(Geometry_pin_key::float_value, "thickness");
}

auto Shell_node::get_used() const -> Fields
{
    Fields used = m_fields;
    used.thickness = get_input(c_first_own_input).get_float(m_fields.thickness);
    return used;
}

auto Shell_node::check_fields(const Fields& fields) -> std::string
{
    if (!std::isfinite(fields.thickness) || !(fields.thickness > 0.0f)) {
        return fmt::format("The thickness is {}; it takes more than 0", fields.thickness);
    }
    if (!std::isfinite(fields.miter_limit) || (fields.miter_limit < 1.0f) || (fields.miter_limit > c_max_miter_limit)) {
        return fmt::format("The miter limit is {}; it takes 1 to {}", fields.miter_limit, c_max_miter_limit);
    }
    return {};
}

auto Shell_node::check_values() const -> std::string
{
    return check_fields(get_used());
}

auto Shell_node::make(const Geometry& source, const Taken_elements& taken) const -> Made
{
    const Fields                    used  = get_used();
    const std::shared_ptr<Geometry> shown = make_mesh_copy(source, "shell source");
    keep_shown_normals(source, get_input(c_geometry_input).normal_style, *shown);
    process_for_graph(*shown);

    const std::shared_ptr<Geometry>         result = std::make_shared<Geometry>("shell");
    erhe::geometry::operation::Shell_result report;
    erhe::geometry::operation::shell(
        *shown, *result, {taken.facets.begin(), taken.facets.end()},
        {.thickness = used.thickness, .side = used.side, .miter_limit = used.miter_limit},
        &report
    );
    if (!report.refusal.empty()) {
        return Made{.refusal = report.refusal};
    }
    finish_operation_geometry(*result);
    Made made{.geometry = result, .normal_style = erhe::primitive::Normal_style::corner_normals};
    if (result->get_mesh().facets.nb() == 0) {
        made.warnings.emplace_back("Every face is open: the mesh is empty");
    }
    if (report.turned_edge_count > 0) {
        made.warnings.push_back(fmt::format(
            "The thickness is more than the mesh has in places: {} edges of a moved surface point backwards and the surfaces cross",
            report.turned_edge_count
        ));
    }
    if (report.limited_vertex_count > 0) {
        made.warnings.push_back(fmt::format("{} vertices are held by the miter limit, so the thickness is less there", report.limited_vertex_count));
    }
    if (report.unmoved_vertex_count > 0) {
        made.warnings.push_back(fmt::format("{} vertices stay in place: the normals of the faces there cancel each other or are none", report.unmoved_vertex_count));
    }
    return made;
}

void Shell_node::parameters_imgui()
{
    const Fields used = get_used();
    bool is_changed = graph_input_row(get_input_pins()[c_first_own_input], "Thickness", m_fields.thickness, used.thickness, Graph_drag{.speed = c_length_drag_speed, .min_value = 0.001f, .max_value = 1000.0f});
    graph_parameter_row("Side");
    int side = static_cast<int>(m_fields.side);
    if (imgui_enum_combo("side", side, c_shell_sides, IM_ARRAYSIZE(c_shell_sides), content_scale())) {
        m_fields.side = static_cast<Shell_side>(side);
        is_changed = true;
    }
    ImGui::SetItemTooltip("%s", "Where the material goes from the surface: inward, outward or half to each side");
    graph_parameter_row("Miter limit");
    is_changed = ImGui::DragFloat("##miter_limit", &m_fields.miter_limit, 0.05f, 1.0f, c_max_miter_limit) || is_changed;
    ImGui::SetItemTooltip("%s", "The longest move of a vertex, in thicknesses; sharper corners are cut short");
    if (is_changed) {
        mark_dirty();
    }
}

void Shell_node::write_parameters(nlohmann::json& out) const
{
    out["thickness"]   = m_fields.thickness;
    out["side"]        = c_shell_sides[static_cast<std::size_t>(m_fields.side)];
    out["miter_limit"] = m_fields.miter_limit;
}

auto Shell_node::read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string
{
    Fields           fields = io_fields;
    Kit_field_reader reader{in};
    reader.read_float("thickness", fields.thickness);
    std::string side{c_shell_sides[static_cast<std::size_t>(fields.side)]};
    reader.read_text("side", side);
    bool is_side = false;
    for (std::size_t i = 0; i < IM_ARRAYSIZE(c_shell_sides); ++i) {
        if (side == c_shell_sides[i]) {
            fields.side = static_cast<Shell_side>(i);
            is_side     = true;
        }
    }
    if (!is_side) {
        reader.refuse("side", "inward, outward or both");
    }
    reader.read_float("miter_limit", fields.miter_limit);
    std::string refusal = reader.finish();
    if (refusal.empty()) {
        refusal = check_fields(fields);
    }
    if (refusal.empty()) {
        io_fields = fields;
    }
    return refusal;
}

auto Shell_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Fields fields = m_fields;
    return read_fields(in, fields);
}

void Shell_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in, m_fields); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

Mirror_node::Mirror_node()
    : Mesh_value_node{"Mirror"}
{
    make_input_pin (Geometry_pin_key::geometry,   "geometry");
    make_input_pin (Geometry_pin_key::vec3_value, "point");
    make_input_pin (Geometry_pin_key::vec3_value, "normal");
    make_output_pin(Geometry_pin_key::geometry,   "geometry");
}

auto Mirror_node::get_used() const -> Fields
{
    Fields used = m_fields;
    used.point  = get_input(c_mirror_point_input ).get_vec3(m_fields.point);
    used.normal = get_input(c_mirror_normal_input).get_vec3(m_fields.normal);
    return used;
}

auto Mirror_node::check_fields(const Fields& fields) -> std::string
{
    if (!is_finite(fields.point)) {
        return "The point is not finite";
    }
    if (!is_finite(fields.normal) || !(glm::length(fields.normal) > 0.0f)) {
        return "The normal is 0, 0, 0 or not finite, which is no direction";
    }
    if (!std::isfinite(fields.weld_distance) || (fields.weld_distance < 0.0f)) {
        return fmt::format("The weld distance is {}; it takes 0 or more", fields.weld_distance);
    }
    return {};
}

void Mirror_node::refuse(std::string&& reason)
{
    m_problem = std::move(reason);
    m_warnings.push_back(m_problem);
    set_output(0, Geometry_payload{});
}

void Mirror_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_warnings.clear();
    m_problem.clear();
    const Fields used = get_used();
    if (std::string refusal = check_fields(used); !refusal.empty()) {
        refuse(std::move(refusal));
        return;
    }
    const std::shared_ptr<Geometry> source = get_input(c_mirror_geometry_input).get_geometry();
    if (!source) {
        set_output(0, Geometry_payload{});
        return;
    }
    const std::shared_ptr<Geometry>          result = std::make_shared<Geometry>("mirror");
    erhe::geometry::operation::Mirror_result report;
    erhe::geometry::operation::mirror(
        *source, *result,
        {
            .point         = GEO::vec3f{used.point.x,  used.point.y,  used.point.z},
            .normal        = GEO::vec3f{used.normal.x, used.normal.y, used.normal.z},
            .original      = used.keep_original ? Mirror_original::kept : Mirror_original::removed,
            .weld_distance = used.weld_distance
        },
        &report
    );
    if (!report.refusal.empty()) {
        refuse(std::move(report.refusal));
        return;
    }
    finish_operation_geometry(*result);
    if (report.halves_overlap) {
        m_warnings.emplace_back("The mesh is on both sides of the plane, so it and its mirror image overlap; cut it at the plane first");
    }
    if (report.non_manifold_edge_count > 0) {
        m_warnings.push_back(fmt::format("{} edges have more than two faces: the mesh touches the plane along them", report.non_manifold_edge_count));
    }
    if ((result->get_mesh().facets.nb() == 0) && (source->get_mesh().facets.nb() > 0)) {
        m_warnings.emplace_back("Every face lies in the plane: the mesh is empty");
    }
    set_output(0, Geometry_payload{.value = result, .normal_style = get_input(c_mirror_geometry_input).normal_style});
}

void Mirror_node::imgui()
{
    const Fields used = get_used();
    graph_input_row(get_input_pins()[c_mirror_geometry_input], "geometry");
    const erhe::graph::Pin& point  = get_input_pins()[c_mirror_point_input];
    const erhe::graph::Pin& normal = get_input_pins()[c_mirror_normal_input];
    bool is_changed = graph_input_row(point, &m_fields.point.x, point.get_links().empty() ? nullptr : &used.point.x, 3);
    ImGui::SetItemTooltip("%s", "A point on the mirror plane");
    is_changed = graph_input_row(normal, &m_fields.normal.x, normal.get_links().empty() ? nullptr : &used.normal.x, 3) || is_changed;
    ImGui::SetItemTooltip("%s", "The direction across the mirror plane, of any length");
    graph_parameter_row("Keep original");
    is_changed = ImGui::Checkbox("##keep_original", &m_fields.keep_original) || is_changed;
    ImGui::BeginDisabled(!m_fields.keep_original);
    graph_parameter_row("Weld distance");
    is_changed = ImGui::DragFloat("##weld_distance", &m_fields.weld_distance, 0.0001f, 0.0f, 1000.0f, "%.4f") || is_changed;
    ImGui::SetItemTooltip("%s", "Vertices this near the plane move onto it and the two halves share them");
    ImGui::EndDisabled();
    if (is_changed) {
        mark_dirty();
    }
    show_warnings();
}

void Mirror_node::write_parameters(nlohmann::json& out) const
{
    write_vec3(out, "point", m_fields.point);
    write_vec3(out, "normal", m_fields.normal);
    out["keep_original"] = m_fields.keep_original;
    out["weld_distance"] = m_fields.weld_distance;
}

auto Mirror_node::read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string
{
    Fields           fields = io_fields;
    Kit_field_reader reader{in};
    reader.read_vec3 ("point",         fields.point);
    reader.read_vec3 ("normal",        fields.normal);
    reader.read_bool ("keep_original", fields.keep_original);
    reader.read_float("weld_distance", fields.weld_distance);
    std::string refusal = reader.finish();
    if (refusal.empty()) {
        refusal = check_fields(fields);
    }
    if (refusal.empty()) {
        io_fields = fields;
    }
    return refusal;
}

auto Mirror_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Fields fields = m_fields;
    return read_fields(in, fields);
}

void Mirror_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in, m_fields); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

} // namespace editor
