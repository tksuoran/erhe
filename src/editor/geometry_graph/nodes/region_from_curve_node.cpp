#include "geometry_graph/nodes/region_from_curve_node.hpp"
#include "geometry_graph/nodes/block_part_node.hpp"
#include "geometry_graph/nodes/region_outline.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_asset_store/key.hpp"
#include "erhe_geometry/region_2d.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_scene/curve.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace editor {

namespace {

constexpr double c_most_span_edges = 65536.0; // as an arc of a region

[[nodiscard]] auto read_fields(const nlohmann::json& in, std::string& out_curve, std::string& io_edge_name, float& io_chord_error) -> std::string
{
    Kit_field_reader reader{in};
    reader.read_text ("curve",       out_curve);
    reader.read_text ("edge_name",   io_edge_name);
    reader.read_float("chord_error", io_chord_error);
    return reader.finish();
}

}

Region_from_curve_node::Region_from_curve_node(App_context& context)
    : Curve_outline_node{context, "Region from Curve", "graph region_from_curve node", "region"}
{
    make_input_pin (Geometry_pin_key::float_value, "chord error");
    make_output_pin(Geometry_pin_key::region,      "region");
}

void Region_from_curve_node::clear_outline()
{
    m_spans.clear();
}

void Region_from_curve_node::take_outline(const erhe::scene::Curve& curve, std::span<const glm::vec3>)
{
    const erhe::math::Curve_path_table& table = curve.get_table();
    for (std::size_t i = 0, end = table.get_span_count(); i < end; ++i) {
        m_spans.push_back(table.get_span(i));
    }
}

void Region_from_curve_node::append_outline(erhe::asset_store::Key_builder& builder) const
{
    builder.add_uint_setting("span_count", m_spans.size());
    for (const erhe::math::Curve_span& span : m_spans) {
        builder.add_uint_setting("shape", static_cast<unsigned int>(span.shape));
        for (const glm::vec3& point : span.control) {
            builder.add_uint_setting("x", std::bit_cast<std::uint32_t>(point.x));
            builder.add_uint_setting("y", std::bit_cast<std::uint32_t>(point.y));
        }
    }
}

void Region_from_curve_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    Curve_outline_node::capture_evaluation_state(live_node);
    m_spans = static_cast<const Region_from_curve_node&>(live_node).m_spans;
}

void Region_from_curve_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Region_from_curve_node& node = static_cast<const Region_from_curve_node&>(from);
    m_problem = node.m_problem;
    m_summary = node.m_summary;
}

// Each cubic span gets so many equal steps of its parameter that no chord is farther from it than the chord error.
auto Region_from_curve_node::make_region(erhe::geometry::Region_2d& out_region) const -> std::string
{
    const double chord_error = get_input(0).get_float(m_chord_error);
    if (std::string refusal = get_chord_error_refusal(chord_error); !refusal.empty()) {
        return refusal;
    }
    std::vector<glm::dvec2> points;
    for (const erhe::math::Curve_span& span : m_spans) {
        const glm::dvec2 p0{span.control[0]};
        const glm::dvec2 p1{span.control[1]};
        const glm::dvec2 p2{span.control[2]};
        const glm::dvec2 p3{span.control[3]};
        points.push_back(p0);
        if (span.shape == erhe::math::Curve_span_shape::line) {
            continue;
        }
        const glm::dvec2 bend_0 = (p0 - (2.0 * p1)) + p2;
        const glm::dvec2 bend_1 = (p1 - (2.0 * p2)) + p3;
        const double     bend   = 6.0 * std::sqrt(std::max((bend_0.x * bend_0.x) + (bend_0.y * bend_0.y), (bend_1.x * bend_1.x) + (bend_1.y * bend_1.y))); // of the second derivative
        const double     steps  = std::max(1.0, std::ceil(std::sqrt(bend / (8.0 * chord_error))));
        if (!(steps <= c_most_span_edges)) {
            return erhe::geometry::c_str(std::isfinite(steps) ? erhe::geometry::Region_status::too_many_points : erhe::geometry::Region_status::not_finite);
        }
        for (double step = 1.0; step < steps; step += 1.0) {
            const double t = step / steps;
            const double s = 1.0 - t;
            points.push_back((((s * s * s) * p0) + ((3.0 * s * s * t) * p1)) + (((3.0 * s * t * t) * p2) + ((t * t * t) * p3)));
        }
    }
    const erhe::geometry::Region_status status = make_region_outline(std::move(points), m_edge_name, out_region);
    return (status == erhe::geometry::Region_status::ok) ? std::string{} : std::string{erhe::geometry::c_str(status)};
}

void Region_from_curve_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_problem.clear();
    m_summary.clear();
    set_output(0, Geometry_payload{});
    if (!has_outline()) {
        return; // the warning of the capture tells why
    }
    const std::shared_ptr<erhe::geometry::Region_2d> region = std::make_shared<erhe::geometry::Region_2d>();
    m_problem = make_region(*region);
    if (m_problem.empty()) {
        m_summary = describe_region(*region);
        set_output(0, Geometry_payload{.value = std::shared_ptr<const erhe::geometry::Region_2d>{region}});
    }
}

auto Region_from_curve_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

auto Region_from_curve_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Curve_outline_node::get_warnings();
    if (!m_problem.empty()) {
        warnings.push_back(fmt::format("No output: {}", m_problem));
    }
    return warnings;
}

void Region_from_curve_node::imgui()
{
    curve_imgui();
    bool is_changed = graph_input_row(get_input_pins()[0], "chord error", m_chord_error, get_input(0).get_float(m_chord_error), Graph_drag{.speed = 0.0001f, .format = "%.4f"});
    ImGui::SetItemTooltip("%s", c_chord_error_tooltip);
    graph_parameter_row("Edge name");
    is_changed = ImGui::InputText("##edge_name", &m_edge_name) || is_changed;
    ImGui::SetItemTooltip("%s", c_edge_name_tooltip);
    if (is_changed) {
        mark_dirty();
    }
    if (!m_summary.empty()) {
        graph_text_line();
        ImGui::TextUnformatted(m_summary.c_str());
    }
    capture_warning_imgui();
    if (!m_problem.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_problem.c_str());
    }
}

void Region_from_curve_node::write_parameters(nlohmann::json& out) const
{
    Curve_outline_node::write_parameters(out);
    out["edge_name"]   = m_edge_name;
    out["chord_error"] = m_chord_error;
}

auto Region_from_curve_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    std::string curve;
    std::string edge_name;
    float       chord_error{0.0f};
    return read_fields(in, curve, edge_name, chord_error);
}

void Region_from_curve_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = refuse_parameters(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    std::string curve;
    static_cast<void>(read_fields(in, curve, m_edge_name, m_chord_error));
    Curve_outline_node::read_parameters(in);
}

}
