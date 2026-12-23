#include "geometry_graph/nodes/formula_profile_node.hpp"

#include "level/kit_profile.hpp"

#include <fmt/format.h>

#include <memory>

namespace editor {

namespace {

constexpr std::size_t c_before_slot = 0;
constexpr std::size_t c_count_slot  = 1;

constexpr Named_pin c_own_inputs[] = {
    {.name = "before", .key = Geometry_pin_key::profile},
    {.name = "count",  .key = Geometry_pin_key::int_value}
};
constexpr Named_pin c_indices[] = {
    {.name = "i", .key = Geometry_pin_key::int_value},
    {.name = "n", .key = Geometry_pin_key::int_value}
};
constexpr Formula_rows_form c_form{
    .title            = "Formula Profile",
    .list             = "a profile",
    .row_form         = "'x; y' or 'x; y; slot'",
    .new_rows         = {"0.5; 0", "0.5; 1"},
    .coordinate_count = 2,
    .slot             = Formula_rows_slot::optional,
    .max_points       = c_max_kit_profile_points,
    .own_inputs       = c_own_inputs,
    .indices          = c_indices,
    .output           = {.name = "profile", .key = Geometry_pin_key::profile}
};

} // anonymous namespace

Formula_profile_node::Formula_profile_node()
    : Formula_rows_node{c_form}
{
}

void Formula_profile_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const Kit_profile> before = get_input(c_before_slot).get_profile();
    m_problem = run_rows(get_input(c_count_slot).get_int(m_count), 1, nullptr);
    const std::size_t before_count = before ? before->points.size() : 0;
    const std::size_t total        = before_count + m_points.size();
    if (m_problem.empty() && (total > c_max_kit_profile_points)) {
        m_problem = fmt::format("{} points; a profile takes at most {}", total, c_max_kit_profile_points);
    }
    if (!m_problem.empty()) {
        set_output(0, Geometry_payload{});
        return;
    }
    const std::shared_ptr<Kit_profile> profile = std::make_shared<Kit_profile>();
    profile->points.reserve(total);
    if (before) {
        profile->points.insert(profile->points.end(), before->points.begin(), before->points.end());
        profile->slots = before->slots;
    }
    for (const glm::vec3& point : m_points) {
        profile->points.emplace_back(point);
    }
    if (!profile->slots.empty() || !m_slots.empty()) {
        profile->slots.resize(before_count, c_kit_part_own_slot);
        profile->slots.insert(profile->slots.end(), m_slots.begin(), m_slots.end());
        profile->slots.resize(total, c_kit_part_own_slot);
    }
    set_output(0, Geometry_payload{.value = std::shared_ptr<const Kit_profile>{profile}});
}

void Formula_profile_node::make_shown(Shown& out) const
{
    const std::shared_ptr<const Kit_profile> before = get_input (c_before_slot).get_profile();
    const std::shared_ptr<const Kit_profile> after  = get_output(0).get_profile();
    out.inputs.push_back(before ? fmt::format("{} points", before->points.size()) : std::string{"none"});
    out.title = after ? fmt::format("= {} points", after->points.size()) : std::string{"no output"};
    if (!m_problem.empty()) {
        out.warnings.push_back(fmt::format("No output: {}", m_problem));
    }
}

void Formula_profile_node::imgui()
{
    show_input_text(c_before_slot);
    count_imgui(c_count_slot, "count", m_count, get_input(c_count_slot).get_int(m_count), "How often the rows run; i counts from 0 and n is the count");
    lists_imgui();
    result_imgui();
}

}
