#include "geometry_graph/nodes/formula_points_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_profile.hpp"

#include "erhe_graph/pin.hpp"

#include <fmt/format.h>

#include <memory>

namespace editor {

namespace {

constexpr std::size_t c_before_slot = 0;
constexpr std::size_t c_count_slot  = 1;
constexpr std::size_t c_around_slot = 2;
constexpr std::size_t c_over_slot   = 3;

constexpr Named_pin c_own_inputs[] = {
    {.name = "before", .key = Geometry_pin_key::points},
    {.name = "count",  .key = Geometry_pin_key::int_value},
    {.name = "around", .key = Geometry_pin_key::int_value},
    {.name = "over",   .key = Geometry_pin_key::profile}
};
constexpr Named_pin c_indices[] = {
    {.name = "i", .key = Geometry_pin_key::int_value},
    {.name = "n", .key = Geometry_pin_key::int_value},
    {.name = "j", .key = Geometry_pin_key::int_value},
    {.name = "m", .key = Geometry_pin_key::int_value},
    {.name = "p", .key = Geometry_pin_key::vec3_value}
};
constexpr Formula_rows_form c_form{
    .title            = "Formula Points",
    .list             = "a list of points",
    .row_form         = "'x; y; z'",
    .new_rows         = {"0; 0; 0", "0; 1; 0"},
    .coordinate_count = 3,
    .slot             = Formula_rows_slot::none,
    .max_points       = c_max_kit_points,
    .own_inputs       = c_own_inputs,
    .indices          = c_indices,
    .output           = {.name = "points", .key = Geometry_pin_key::points}
};

} // anonymous namespace

Formula_points_node::Formula_points_node()
    : Formula_rows_node{c_form}
{
}

auto Formula_points_node::get_count() const -> int
{
    const std::shared_ptr<const Kit_profile> over = get_input(c_over_slot).get_profile();
    return over ? static_cast<int>(over->points.size()) : get_input(c_count_slot).get_int(m_count);
}

void Formula_points_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Point_cloud> before = get_input(c_before_slot).get_points();
    const std::shared_ptr<const Kit_profile> over   = get_input(c_over_slot).get_profile();
    m_problem = (!over && is_linked(get_input_pins()[c_over_slot]))
        ? std::string{"the profile of 'over' has no output"}
        : run_rows(get_count(), get_input(c_around_slot).get_int(m_around), over.get());
    const std::size_t total = (before ? before->positions.size() : 0) + m_points.size();
    if (m_problem.empty() && (total > c_max_kit_points)) {
        m_problem = fmt::format("{} points; a list of points takes at most {}", total, c_max_kit_points);
    }
    if (!m_problem.empty()) {
        set_output(0, Geometry_payload{});
        return;
    }
    const std::shared_ptr<Point_cloud> points = std::make_shared<Point_cloud>();
    points->positions.reserve(total);
    if (before) {
        points->positions.insert(points->positions.end(), before->positions.begin(), before->positions.end());
    }
    points->positions.insert(points->positions.end(), m_points.begin(), m_points.end());
    set_output(0, Geometry_payload{.value = points});
}

void Formula_points_node::make_shown(Shown& out) const
{
    const std::shared_ptr<const Point_cloud> before = get_input (c_before_slot).get_points();
    const std::shared_ptr<const Kit_profile> over   = get_input (c_over_slot).get_profile();
    const std::shared_ptr<const Point_cloud> after  = get_output(0).get_points();
    out.inputs.resize(c_over_slot + 1);
    out.inputs[c_before_slot] = before ? fmt::format("{} points", before->positions.size()) : std::string{"none"};
    out.inputs[c_over_slot]   = over   ? fmt::format("{} points", over->points.size())      : std::string{"none"};
    out.title = after ? fmt::format("= {} points", after->positions.size()) : std::string{"no output"};
    if (!m_problem.empty()) {
        out.warnings.push_back(fmt::format("No output: {}", m_problem));
    }
}

void Formula_points_node::imgui()
{
    show_input_text(c_before_slot);
    show_input_text(c_over_slot);
    const bool is_over = is_linked(get_input_pins()[c_over_slot]);
    ImGui::BeginDisabled(is_over); // the profile has the count
    count_imgui(c_count_slot,  "count",  m_count,  get_count(), "How often the rows run; i counts from 0 and n is the count, that of the points of 'over' where one is linked");
    ImGui::EndDisabled();
    count_imgui(c_around_slot, "around", m_around, get_input(c_around_slot).get_int(m_around), "How often each row of a point runs at an index: the points of its ring; j counts from 0 and m is this number");
    lists_imgui();
    result_imgui();
}

}
