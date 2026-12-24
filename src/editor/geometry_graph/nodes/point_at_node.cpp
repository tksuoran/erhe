#include "geometry_graph/nodes/point_at_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <memory>

namespace editor {

namespace {

constexpr std::size_t c_points_slot = 0;
constexpr std::size_t c_index_slot  = 1;

} // anonymous namespace

Point_at_node::Point_at_node()
    : Shown_text_node{"Point At"}
{
    make_input_pin (Geometry_pin_key::points,      "points");
    make_input_pin (Geometry_pin_key::int_value,   "index");
    make_output_pin(Geometry_pin_key::float_value, "x");
    make_output_pin(Geometry_pin_key::float_value, "y");
    make_output_pin(Geometry_pin_key::float_value, "z");
}

void Point_at_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Point_cloud> points = get_input(c_points_slot).get_points();
    const int                                index  = get_input(c_index_slot).get_int(m_index);
    const std::int64_t                       count  = points ? static_cast<std::int64_t>(points->positions.size()) : 0;
    const std::int64_t                       place  = (index < 0) ? (count + index) : index;
    m_problem.clear();
    if (!points) {
        m_problem = "there is no list of points";
    } else if ((place < 0) || (place >= count)) {
        m_problem = fmt::format("the list has {} points and none at {}", count, index);
    }
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        set_output(
            static_cast<std::size_t>(axis),
            m_problem.empty() ? Geometry_payload{.value = points->positions[static_cast<std::size_t>(place)][axis]} : Geometry_payload{}
        );
    }
}

auto Point_at_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Point_at_node::take_evaluation_state(const Geometry_graph_node& from)
{
    m_problem = static_cast<const Point_at_node&>(from).m_problem;
}

void Point_at_node::make_shown(Shown& out) const
{
    const std::shared_ptr<const Point_cloud> points = get_input(c_points_slot).get_points();
    out.inputs = {points ? fmt::format("{} points", points->positions.size()) : std::string{"none"}};
    if (!m_problem.empty()) {
        out.warnings.push_back(fmt::format("No output: {}", m_problem));
    }
}

void Point_at_node::imgui()
{
    show_input_text(c_points_slot);
    if (graph_input_row(get_input_pins()[c_index_slot], "index", m_index, get_input(c_index_slot).get_int(m_index), Graph_drag{.speed = 0.05f})) {
        mark_dirty();
    }
    ImGui::SetItemTooltip("%s", "Which point of the list, from 0; below 0 it counts from the end: -1 is the last");
    for (std::size_t i = 0; i < 3; ++i) {
        const Geometry_payload& output = get_output(i);
        graph_text_line();
        if (output.has_value()) {
            ImGui::Text("%c = %.4f", "xyz"[i], static_cast<double>(output.get_float()));
        } else {
            ImGui::Text("%c -", "xyz"[i]);
        }
        graph_line_pin(get_output_pins()[i]);
    }
    graph_show_warnings(get_shown().warnings);
}

void Point_at_node::write_parameters(nlohmann::json& out) const
{
    out["index"] = m_index;
}

auto Point_at_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    int              index = m_index;
    Kit_field_reader reader{in};
    reader.read_int("index", index);
    return reader.finish();
}

void Point_at_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = refuse_parameters(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    Kit_field_reader reader{in};
    reader.read_int("index", m_index);
    mark_dirty();
}

}
