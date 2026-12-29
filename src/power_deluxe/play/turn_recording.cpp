#include "turn_recording.hpp"

#include <algorithm>
#include <utility>

namespace power_deluxe {

namespace {

[[nodiscard]] auto is_same(const Unit_place& lhs, const Unit_place& rhs) -> bool
{
    return (lhs.player == rhs.player) && (lhs.type == rhs.type) && (lhs.location == rhs.location) && (lhs.mode == rhs.mode);
}

}

void Turn_recording::clear()
{
    m_start.reset();
    begin();
}

void Turn_recording::set_start(const Player_view& view)
{
    m_start = view;
}

void Turn_recording::begin()
{
    m_steps  .clear();
    m_places .clear();
    m_reports.clear();
}

void Turn_recording::add_step(const Player_view& view, const std::optional<Tile_coordinate> location, const bool has_report)
{
    const bool is_same_terrain = !m_steps.empty() && (*m_steps.back().terrain == view.known_terrain);
    Step& step = m_steps.emplace_back();
    step.terrain       = is_same_terrain ? m_steps[m_steps.size() - 2].terrain : std::make_shared<const Known_terrain>(view.known_terrain);
    step.view          = view;
    step.view.known_terrain = Known_terrain{};
    step.location      = location;
    step.has_report    = has_report;
}

void Turn_recording::add(const Player_view& view, const View_step& view_step, const std::span<const Report> reports)
{
    if (m_steps.empty()) {
        const Player_view& start = m_start.has_value() ? m_start.value() : view; // the first view of a game is nothing to look back at
        make_view_step(start, m_start_step);
        add_step(start, std::nullopt, false);
        m_places = m_start_step.units;
        if (!m_start.has_value()) {
            return;
        }
    }
    std::optional<Tile_coordinate> location = find_location(view_step);
    if (reports.empty() && !location.has_value()) {
        return;
    }
    const auto i = std::find_if(reports.begin(), reports.end(), [](const Report& report) -> bool { return report.location.has_value(); });
    if (i != reports.end()) {
        location = i->location;
    }
    add_step(view, location, !reports.empty());
    for (const Report& report : reports) {
        m_reports.push_back(report);
        m_reports.back().position = get_end();
    }
    m_places = view_step.units;
}

auto Turn_recording::find_location(const View_step& view_step) const -> std::optional<Tile_coordinate>
{
    for (const Unit_place& unit : view_step.units) {
        const Unit_place* const before = find_place(m_places, unit.id);
        if ((before == nullptr) || !is_same(*before, unit)) {
            return unit.location;
        }
    }
    for (const Unit_place& unit : m_places) {
        if (view_step.find_unit(unit.id) == nullptr) {
            return unit.location;
        }
    }
    return std::nullopt;
}

auto Turn_recording::get_end() const -> std::size_t
{
    return m_steps.empty() ? 0 : (m_steps.size() - 1);
}

auto Turn_recording::get_reports() const -> std::span<const Report>
{
    return m_reports;
}

auto Turn_recording::get_location(const std::size_t position) const -> std::optional<Tile_coordinate>
{
    return m_steps[position].location;
}

auto Turn_recording::has_report(const std::size_t position) const -> bool
{
    return m_steps[position].has_report;
}

void Turn_recording::get_view(const std::size_t position, Player_view& out_view) const
{
    const Step& step = m_steps[position];
    out_view               = step.view;
    out_view.known_terrain = *step.terrain;
}

} // namespace power_deluxe
