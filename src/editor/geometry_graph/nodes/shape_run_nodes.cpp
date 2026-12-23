#include "geometry_graph/nodes/shape_run_nodes.hpp"

#include "editor_log.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_graph/pin.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <iterator>
#include <utility>

namespace editor {

namespace {

constexpr std::array<const char*, 6> c_agent_outputs{"height", "radius", "max climb", "max slope", "clear width", "clear height"};
constexpr std::size_t                c_own_slot = 0;
constexpr int                        c_most_count = 4096;

} // anonymous namespace

Agent_node::Agent_node()
    : Geometry_graph_node{"Agent"}
{
    for (const char* const name : c_agent_outputs) {
        make_output_pin(Geometry_pin_key::float_value, name);
    }
}

auto Agent_node::get_values() const -> std::array<float, 6>
{
    return {
        m_agent.height, m_agent.radius, m_agent.max_climb, m_agent.max_slope_degrees,
        (2.0f * m_agent.radius) + kit_opening_margin, m_agent.height + kit_opening_margin
    };
}

void Agent_node::set_agent(const Kit_agent& agent)
{
    const std::array<float, 6> before = get_values();
    m_agent = agent;
    if (get_values() != before) {
        mark_dirty();
    }
}

void Agent_node::evaluate(Geometry_graph&)
{
    const std::array<float, 6> values = get_values();
    for (std::size_t i = 0; i < values.size(); ++i) {
        set_output(i, Geometry_payload{.value = values[i]});
    }
}

void Agent_node::imgui()
{
    const std::array<float, 6> values = get_values();
    for (std::size_t i = 0; i < values.size(); ++i) {
        graph_parameter_row(c_agent_outputs[i]);
        graph_line_pin(get_output_pins()[i]);
        ImGui::Text((i == 3) ? "%.1f deg" : "%.2f m", static_cast<double>(values[i]));
    }
}

Detail_node::Detail_node()
    : Geometry_graph_node{"Detail"}
{
    make_input_pin (Geometry_pin_key::int_value,   "own");
    make_output_pin(Geometry_pin_key::int_value,   "count");
    make_output_pin(Geometry_pin_key::float_value, "factor");
}

void Detail_node::set_factor(const float factor)
{
    if (m_factor != factor) {
        m_factor = factor;
        mark_dirty();
    }
}

void Detail_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    set_output(0, Geometry_payload{.value = kit_detail_count(m_factor, get_input(c_own_slot).get_int(m_own), m_least, m_most, m_dimensions, m_step)});
    set_output(1, Geometry_payload{.value = m_factor});
}

void Detail_node::imgui()
{
    const auto drag = [](const char* const label, int& value, const int least, const int most) -> bool {
        ImGui::PushID(label);
        graph_parameter_row(label);
        const bool is_changed = ImGui::DragInt("##value", &value, 0.05f, least, most, "%d", ImGuiSliderFlags_AlwaysClamp);
        ImGui::PopID();
        return is_changed;
    };
    const erhe::graph::Pin& own_pin   = get_input_pins()[c_own_slot];
    const bool              is_linked = !own_pin.get_links().empty();
    int                     own       = get_input(c_own_slot).get_int(m_own);
    ImGui::BeginDisabled(is_linked);
    bool is_changed = drag("own", is_linked ? own : m_own, 0, c_most_count);
    graph_line_pin(own_pin);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", "The count at the default detail");
    is_changed = drag("Least",      m_least,      0, c_most_count) || is_changed;
    is_changed = drag("Most",       m_most,       0, c_most_count) || is_changed;
    is_changed = drag("Dimensions", m_dimensions, 1, 3)            || is_changed;
    ImGui::SetItemTooltip("%s", "How many dimensions of the mesh the count resolves: 1 for the points of a ring, 2 for a grid");
    is_changed = drag("Step",       m_step,       1, 64)           || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    graph_text_line();
    ImGui::Text("= %d at factor %.2f", get_output(0).get_int(), static_cast<double>(get_output(1).get_float()));
}

auto Detail_node::read_fields(const nlohmann::json& in) -> std::string
{
    Kit_field_reader                           reader{in};
    std::array<int, 5>                         values{m_own, m_least, m_most, m_dimensions, m_step};
    constexpr std::array<const char*, 5>       c_keys{"own", "least", "most", "dimensions", "step"};
    constexpr std::array<std::pair<int, int>, 5> c_ranges{{{0, c_most_count}, {0, c_most_count}, {0, c_most_count}, {1, 3}, {1, 64}}};
    for (std::size_t i = 0; i < values.size(); ++i) {
        reader.read_int_in(c_keys[i], c_ranges[i].first, c_ranges[i].second, values[i]);
    }
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_own        = values[0];
    m_least      = values[1];
    m_most       = values[2];
    m_dimensions = values[3];
    m_step       = values[4];
    return {};
}

auto Detail_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Detail_node read;
    return read.read_fields(in);
}

void Detail_node::write_parameters(nlohmann::json& out) const
{
    out["own"]        = m_own;
    out["least"]      = m_least;
    out["most"]       = m_most;
    out["dimensions"] = m_dimensions;
    out["step"]       = m_step;
}

void Detail_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        log_graph_editor->warn("{} node: {}; its fields stay as they were", get_name(), refusal);
        return;
    }
    mark_dirty();
}

}
