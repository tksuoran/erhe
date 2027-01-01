#include "geometry_graph/nodes/modifier_nodes.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_mesh_builder.hpp"

#include "erhe_geometry/geogram_input.hpp"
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
using erhe::geometry::operation::Decimate_borders;
using erhe::geometry::operation::Decimate_target;
using erhe::geometry::operation::Deform_mode;
using erhe::geometry::operation::Mesh_axis;
using erhe::geometry::operation::Mirror_original;
using erhe::geometry::operation::Shell_side;

namespace {

constexpr const char* c_shell_sides[]    = {"inward", "outward", "both"}; // Shell_side
constexpr float       c_length_drag_speed = 0.002f;
constexpr float       c_max_miter_limit   = 100.0f;

constexpr std::size_t c_mirror_geometry_input = 0;
constexpr std::size_t c_mirror_point_input    = 1;
constexpr std::size_t c_mirror_normal_input   = 2;

constexpr const char* c_axis_names[]       = {"x", "y", "z"};   // Mesh_axis
constexpr const char* c_decimate_targets[] = {"ratio", "error"}; // Decimate_target
constexpr float       c_angle_drag_speed   = 0.5f;
constexpr float       c_scale_drag_speed   = 0.01f;

constexpr std::size_t c_deform_geometry_input = 0;
constexpr std::size_t c_deform_center_input   = 1;
constexpr std::size_t c_deform_amount_input   = 2; // angle, or the first scale of a taper
constexpr std::size_t c_deform_scale_b_input  = 3;

constexpr std::size_t c_decimate_geometry_input = 0;
constexpr std::size_t c_decimate_ratio_input    = 1;
constexpr std::size_t c_decimate_error_input    = 2;

// The one name of the list, or a refusal of the reader.
void read_choice(Kit_field_reader& reader, const char* const key, const char* const* const names, const int count, const char* const wanted, int& io_index)
{
    std::string text{names[io_index]};
    reader.read_text(key, text);
    for (int i = 0; i < count; ++i) {
        if (text == names[i]) {
            io_index = i;
            return;
        }
    }
    reader.refuse(key, wanted);
}

// The facet attributes of a level kit shape go to the facets that were cut from theirs.
template <typename T>
void copy_kit_attribute(const GEO::Mesh& source, GEO::Mesh& result, const char* const name, const std::vector<GEO::index_t>& source_facets)
{
    if (!source.facets.attributes().is_defined(name)) {
        return;
    }
    const GEO::Attribute<T> from{source.facets.attributes(), name};
    GEO::Attribute<T>       to  {result.facets.attributes(), name};
    for (const GEO::index_t facet : result.facets) {
        to[facet] = from[source_facets[facet]];
    }
}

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

Deform_node::Deform_node(const Deform_mode mode)
    : Mesh_value_node{(mode == Deform_mode::bend) ? "Bend" : (mode == Deform_mode::twist) ? "Twist" : "Taper"}
    , m_mode         {mode}
{
    make_input_pin(Geometry_pin_key::geometry,   "geometry");
    make_input_pin(Geometry_pin_key::vec3_value, "center");
    if (mode == Deform_mode::taper) {
        make_input_pin(Geometry_pin_key::float_value, "scale_a");
        make_input_pin(Geometry_pin_key::float_value, "scale_b");
    } else {
        make_input_pin(Geometry_pin_key::float_value, "angle");
    }
    make_output_pin(Geometry_pin_key::geometry, "geometry");
}

auto Deform_node::get_used() const -> Fields
{
    Fields used = m_fields;
    used.center = get_input(c_deform_center_input).get_vec3(m_fields.center);
    if (m_mode == Deform_mode::taper) {
        used.scale_a = get_input(c_deform_amount_input ).get_float(m_fields.scale_a);
        used.scale_b = get_input(c_deform_scale_b_input).get_float(m_fields.scale_b);
    } else {
        used.angle = get_input(c_deform_amount_input).get_float(m_fields.angle);
    }
    return used;
}

auto Deform_node::check_fields(const Fields& fields) const -> std::string
{
    if (!is_finite(fields.center)) {
        return "The center is not finite";
    }
    if ((m_mode == Deform_mode::bend) && (fields.toward == fields.axis)) {
        return "A bend takes a direction that is not its axis";
    }
    if ((fields.cuts < 0) || (fields.cuts > erhe::geometry::operation::c_max_deform_cuts)) {
        return fmt::format("The cuts are {}; they take 0 to {}", fields.cuts, erhe::geometry::operation::c_max_deform_cuts);
    }
    if (!fields.limits_from_bounds && !(std::isfinite(fields.low) && std::isfinite(fields.high) && (fields.low < fields.high))) {
        return fmt::format("The limits are {} to {}; the low one takes less than the high one", fields.low, fields.high);
    }
    if (m_mode == Deform_mode::taper) {
        if (!(std::isfinite(fields.scale_a) && (fields.scale_a > 0.0f) && std::isfinite(fields.scale_b) && (fields.scale_b > 0.0f))) {
            return fmt::format("The scale at the end is {}, {}; it takes more than 0", fields.scale_a, fields.scale_b);
        }
    } else if (!std::isfinite(fields.angle)) {
        return "The angle is not finite";
    }
    return {};
}

auto Deform_node::make_options(const Fields& fields) const -> erhe::geometry::operation::Deform_options
{
    erhe::geometry::operation::Deform_options options{
        .mode      = m_mode,
        .axis      = fields.axis,
        .toward    = fields.toward,
        .center    = glm::dvec3{fields.center},
        .cuts      = fields.cuts,
        .angle     = static_cast<double>(fields.angle),
        .end_scale = glm::dvec2{fields.scale_a, fields.scale_b}
    };
    if (!fields.limits_from_bounds) {
        options.limits = std::pair<double, double>{fields.low, fields.high};
    }
    return options;
}

void Deform_node::refuse(std::string&& reason)
{
    m_problem = std::move(reason);
    m_warnings.push_back(m_problem);
    set_output(0, Geometry_payload{});
}

void Deform_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_warnings.clear();
    m_problem.clear();
    const Fields used = get_used();
    if (std::string refusal = check_fields(used); !refusal.empty()) {
        refuse(std::move(refusal));
        return;
    }
    const std::shared_ptr<Geometry> source = get_input(c_deform_geometry_input).get_geometry();
    const erhe::geometry::operation::Deform_options options = make_options(used);
    if (!source || erhe::geometry::operation::is_identity(options) || (source->get_mesh().vertices.nb() == 0)) {
        set_output(0, get_input(c_deform_geometry_input));
        return;
    }
    const std::shared_ptr<Geometry> shown = make_mesh_copy(*source, "deform source");
    keep_shown_normals(*source, get_input(c_deform_geometry_input).normal_style, *shown);
    const std::shared_ptr<Geometry>          result = std::make_shared<Geometry>("deform");
    erhe::geometry::operation::Deform_result report;
    try {
        process_for_graph(*shown);
        erhe::geometry::operation::deform_simple(*shown, *result, options, &report);
    } catch (const erhe::geometry::Geogram_input_error& error) {
        report.refusal = error.what();
    }
    if (!report.refusal.empty()) {
        refuse(std::move(report.refusal));
        return;
    }
    if (options.cuts > 0) {
        copy_kit_attribute<GEO::index_t>(shown->get_mesh(), result->get_mesh(), c_kit_slot_attribute,           report.source_facets);
        copy_kit_attribute<GEO::index_t>(shown->get_mesh(), result->get_mesh(), c_kit_texture_kind_attribute,   report.source_facets);
        copy_kit_attribute<GEO::vec2f  >(shown->get_mesh(), result->get_mesh(), c_kit_texture_period_attribute, report.source_facets);
    }
    finish_operation_geometry(*result);
    if (report.folded_vertex_count > 0) {
        m_warnings.push_back(fmt::format(
            "The angle is more than the mesh has room for: {} vertices are past the center of the arc and the mesh crosses itself",
            report.folded_vertex_count
        ));
    }
    set_output(0, Geometry_payload{.value = result, .normal_style = erhe::primitive::Normal_style::corner_normals});
}

void Deform_node::imgui()
{
    const Fields used = get_used();
    graph_input_row(get_input_pins()[c_deform_geometry_input], "geometry");
    const erhe::graph::Pin& center = get_input_pins()[c_deform_center_input];
    bool is_changed = false;
    graph_parameter_row("Axis");
    int axis = static_cast<int>(m_fields.axis);
    if (imgui_enum_combo("axis", axis, c_axis_names, IM_ARRAYSIZE(c_axis_names), content_scale())) {
        if (static_cast<Mesh_axis>(axis) == m_fields.toward) {
            m_fields.toward = m_fields.axis; // the two stay different
        }
        m_fields.axis = static_cast<Mesh_axis>(axis);
        is_changed = true;
    }
    if (m_mode == Deform_mode::bend) {
        graph_parameter_row("Toward");
        int toward = static_cast<int>(m_fields.toward);
        if (imgui_enum_combo("toward", toward, c_axis_names, IM_ARRAYSIZE(c_axis_names), content_scale())) {
            if (static_cast<Mesh_axis>(toward) == m_fields.axis) {
                m_fields.axis = m_fields.toward;
            }
            m_fields.toward = static_cast<Mesh_axis>(toward);
            is_changed = true;
        }
        ImGui::SetItemTooltip("%s", "A positive angle bends the mesh this way");
    }
    if (m_mode == Deform_mode::taper) {
        const Graph_drag scale_drag{.speed = c_scale_drag_speed, .min_value = 0.001f, .max_value = 1000.0f};
        is_changed = graph_input_row(get_input_pins()[c_deform_amount_input],  "Scale A", m_fields.scale_a, used.scale_a, scale_drag) || is_changed;
        ImGui::SetItemTooltip("%s", "The scale at the end, of the first of the two other axes");
        is_changed = graph_input_row(get_input_pins()[c_deform_scale_b_input], "Scale B", m_fields.scale_b, used.scale_b, scale_drag) || is_changed;
        ImGui::SetItemTooltip("%s", "The scale at the end, of the second of the two other axes");
    } else {
        is_changed = graph_input_row(get_input_pins()[c_deform_amount_input], "Angle", m_fields.angle, used.angle, Graph_drag{.speed = c_angle_drag_speed, .min_value = -3600.0f, .max_value = 3600.0f}) || is_changed;
        ImGui::SetItemTooltip("%s", "Degrees over the range");
    }
    is_changed = graph_input_row(center, &m_fields.center.x, center.get_links().empty() ? nullptr : &used.center.x, 3) || is_changed;
    ImGui::SetItemTooltip("%s", "A point of the line that stays in place");
    graph_parameter_row("Cuts");
    is_changed = ImGui::DragInt("##cuts", &m_fields.cuts, 0.2f, 0, erhe::geometry::operation::c_max_deform_cuts) || is_changed;
    ImGui::SetItemTooltip("%s", "Faces are cut at this many planes across the range, so they can curve");
    graph_parameter_row("From bounds");
    is_changed = ImGui::Checkbox("##limits_from_bounds", &m_fields.limits_from_bounds) || is_changed;
    ImGui::BeginDisabled(m_fields.limits_from_bounds);
    graph_parameter_row("Low");
    is_changed = ImGui::DragFloat("##low", &m_fields.low, c_length_drag_speed) || is_changed;
    graph_parameter_row("High");
    is_changed = ImGui::DragFloat("##high", &m_fields.high, c_length_drag_speed) || is_changed;
    ImGui::EndDisabled();
    if (is_changed) {
        mark_dirty();
    }
    show_warnings();
}

void Deform_node::write_parameters(nlohmann::json& out) const
{
    out["axis"] = c_axis_names[static_cast<std::size_t>(m_fields.axis)];
    if (m_mode == Deform_mode::bend) {
        out["toward"] = c_axis_names[static_cast<std::size_t>(m_fields.toward)];
    }
    write_vec3(out, "center", m_fields.center);
    out["limits_from_bounds"] = m_fields.limits_from_bounds;
    out["low"]  = m_fields.low;
    out["high"] = m_fields.high;
    out["cuts"] = m_fields.cuts;
    if (m_mode == Deform_mode::taper) {
        out["scale_a"] = m_fields.scale_a;
        out["scale_b"] = m_fields.scale_b;
    } else {
        out["angle"] = m_fields.angle;
    }
}

auto Deform_node::read_fields(const nlohmann::json& in, Fields& io_fields) const -> std::string
{
    Fields           fields = io_fields;
    Kit_field_reader reader{in};
    int axis = static_cast<int>(fields.axis);
    read_choice(reader, "axis", c_axis_names, IM_ARRAYSIZE(c_axis_names), "x, y or z", axis);
    fields.axis = static_cast<Mesh_axis>(axis);
    if (m_mode == Deform_mode::bend) {
        int toward = static_cast<int>(fields.toward);
        read_choice(reader, "toward", c_axis_names, IM_ARRAYSIZE(c_axis_names), "x, y or z", toward);
        fields.toward = static_cast<Mesh_axis>(toward);
    }
    reader.read_vec3 ("center",             fields.center);
    reader.read_bool ("limits_from_bounds", fields.limits_from_bounds);
    reader.read_float("low",                fields.low);
    reader.read_float("high",               fields.high);
    reader.read_int  ("cuts",               fields.cuts);
    if (m_mode == Deform_mode::taper) {
        reader.read_float("scale_a", fields.scale_a);
        reader.read_float("scale_b", fields.scale_b);
    } else {
        reader.read_float("angle", fields.angle);
    }
    std::string refusal = reader.finish();
    if (refusal.empty()) {
        refusal = check_fields(fields);
    }
    if (refusal.empty()) {
        io_fields = fields;
    }
    return refusal;
}

auto Deform_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Fields fields = m_fields;
    return read_fields(in, fields);
}

void Deform_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in, m_fields); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

Decimate_node::Decimate_node()
    : Mesh_value_node{"Decimate"}
{
    make_input_pin (Geometry_pin_key::geometry,    "geometry");
    make_input_pin (Geometry_pin_key::float_value, "ratio");
    make_input_pin (Geometry_pin_key::float_value, "error");
    make_output_pin(Geometry_pin_key::geometry,    "geometry");
}

auto Decimate_node::get_used() const -> Fields
{
    Fields used = m_fields;
    used.ratio = get_input(c_decimate_ratio_input).get_float(m_fields.ratio);
    used.error = get_input(c_decimate_error_input).get_float(m_fields.error);
    return used;
}

auto Decimate_node::check_fields(const Fields& fields) -> std::string
{
    if (!((fields.ratio > 0.0f) && (fields.ratio <= 1.0f))) {
        return fmt::format("The ratio is {}; it takes more than 0 and at most 1", fields.ratio);
    }
    if (!(std::isfinite(fields.error) && (fields.error >= 0.0f))) {
        return fmt::format("The error is {}; it takes 0 or more", fields.error);
    }
    return {};
}

void Decimate_node::refuse(std::string&& reason)
{
    m_problem = std::move(reason);
    m_warnings.push_back(m_problem);
    set_output(0, Geometry_payload{});
}

void Decimate_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_warnings.clear();
    m_problem.clear();
    const Fields used = get_used();
    if (std::string refusal = check_fields(used); !refusal.empty()) {
        refuse(std::move(refusal));
        return;
    }
    const std::shared_ptr<Geometry> source = get_input(c_decimate_geometry_input).get_geometry();
    const bool keeps_all = (used.target == Decimate_target::ratio) && (used.ratio == 1.0f);
    if (!source || keeps_all || (source->get_mesh().facets.nb() == 0)) {
        set_output(0, get_input(c_decimate_geometry_input));
        return;
    }
    const std::shared_ptr<Geometry> shown = make_mesh_copy(*source, "decimate source");
    std::vector<uint32_t> groups; // one per material slot
    if (source->get_mesh().facets.attributes().is_defined(c_kit_slot_attribute)) {
        read_kit_facet_slots(source->get_mesh(), groups);
    }
    const std::shared_ptr<Geometry>            result = std::make_shared<Geometry>("decimate");
    erhe::geometry::operation::Decimate_result report;
    try {
        keep_shown_normals(*source, get_input(c_decimate_geometry_input).normal_style, *shown);
        process_for_graph(*shown);
        erhe::geometry::operation::decimate_by_simplification(
            *shown, *result,
            {
                .target  = used.target,
                .ratio   = used.ratio,
                .error   = used.error,
                .borders = used.lock_borders ? Decimate_borders::locked : Decimate_borders::free
            },
            groups, &report
        );
    } catch (const erhe::geometry::Geogram_input_error& error) {
        report.refusal = error.what();
    }
    if (!report.refusal.empty()) {
        refuse(std::move(report.refusal));
        return;
    }
    finish_operation_geometry(*result);
    if ((used.target == Decimate_target::ratio) && (report.triangle_count > (report.target_triangle_count + 2))) {
        m_warnings.push_back(fmt::format("The ratio asks for {} triangles; the mesh keeps {}", report.target_triangle_count, report.triangle_count));
    }
    set_output(0, Geometry_payload{.value = result, .normal_style = erhe::primitive::Normal_style::corner_normals});
}

void Decimate_node::imgui()
{
    const Fields used = get_used();
    graph_input_row(get_input_pins()[c_decimate_geometry_input], "geometry");
    bool is_changed = false;
    graph_parameter_row("Target");
    int target = static_cast<int>(m_fields.target);
    if (imgui_enum_combo("target", target, c_decimate_targets, IM_ARRAYSIZE(c_decimate_targets), content_scale())) {
        m_fields.target = static_cast<Decimate_target>(target);
        is_changed = true;
    }
    ImGui::SetItemTooltip("%s", "Keep a share of the triangles, or as few as stay within a distance");
    is_changed = graph_input_row(get_input_pins()[c_decimate_ratio_input], "Ratio", m_fields.ratio, used.ratio, Graph_drag{.speed = c_scale_drag_speed, .min_value = 0.001f, .max_value = 1.0f}) || is_changed;
    is_changed = graph_input_row(get_input_pins()[c_decimate_error_input], "Error", m_fields.error, used.error, Graph_drag{.speed = c_length_drag_speed, .min_value = 0.0f, .max_value = 1000.0f}) || is_changed;
    graph_parameter_row("Lock borders");
    is_changed = ImGui::Checkbox("##lock_borders", &m_fields.lock_borders) || is_changed;
    ImGui::SetItemTooltip("%s", "Vertices at the boundary of the mesh stay");
    if (is_changed) {
        mark_dirty();
    }
    show_warnings();
}

void Decimate_node::write_parameters(nlohmann::json& out) const
{
    out["target"]       = c_decimate_targets[static_cast<std::size_t>(m_fields.target)];
    out["ratio"]        = m_fields.ratio;
    out["error"]        = m_fields.error;
    out["lock_borders"] = m_fields.lock_borders;
}

auto Decimate_node::read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string
{
    Fields           fields = io_fields;
    Kit_field_reader reader{in};
    int target = static_cast<int>(fields.target);
    read_choice(reader, "target", c_decimate_targets, IM_ARRAYSIZE(c_decimate_targets), "ratio or error", target);
    fields.target = static_cast<Decimate_target>(target);
    reader.read_float("ratio",        fields.ratio);
    reader.read_float("error",        fields.error);
    reader.read_bool ("lock_borders", fields.lock_borders);
    std::string refusal = reader.finish();
    if (refusal.empty()) {
        refusal = check_fields(fields);
    }
    if (refusal.empty()) {
        io_fields = fields;
    }
    return refusal;
}

auto Decimate_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Fields fields = m_fields;
    return read_fields(in, fields);
}

void Decimate_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in, m_fields); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

} // namespace editor
