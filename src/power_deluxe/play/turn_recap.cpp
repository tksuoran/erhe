#include "turn_recap.hpp"

#include "turn_recording.hpp"

#include <algorithm>
#include <utility>

namespace power_deluxe {

Turn_recap::Turn_recap() = default;

Turn_recap::~Turn_recap() noexcept = default;

void Turn_recap::set_place_handler(Place_handler handler)
{
    m_place_handler = std::move(handler);
}

void Turn_recap::open(std::shared_ptr<const Tiles> tiles, const Turn_recording& recording)
{
    close();
    m_tiles     = std::move(tiles);
    m_recording = &recording;
    m_position  = recording.get_end();
    recording.get_view(m_position, m_view);
    for (const Report& report : recording.get_reports()) {
        m_reports.add(report);
    }
}

void Turn_recap::hold(std::shared_ptr<const Tiles> tiles, const Player_view& view, const Report_log& reports)
{
    close();
    m_tiles      = std::move(tiles);
    m_view       = view;
    m_reports    = reports;
    m_is_holding = true;
}

void Turn_recap::close()
{
    pause();
    m_is_holding = false;
    m_recording = nullptr;
    m_tiles.reset();
    m_reports.clear();
    m_selected_hex.reset();
    m_selected_unit = no_unit_id;
    m_position      = 0;
}

void Turn_recap::start()
{
    show_view(Step_kind::jump); // open() and hold() have set it
}

auto Turn_recap::update(const double time_s, const Map_motion motion) -> Recap_state
{
    if (!m_is_playing) {
        return Recap_state::shown;
    }
    const double elapsed_s = m_last_time_s.has_value() ? std::max(0.0, time_s - m_last_time_s.value()) : 0.0;
    m_last_time_s = time_s;
    if (motion == Map_motion::running) {
        return Recap_state::shown; // each step is seen to its end
    }
    m_hold_s -= elapsed_s;
    if (m_hold_s > 0.0) {
        return Recap_state::shown;
    }
    if (m_position == get_end()) {
        pause();
        return Recap_state::played_to_end;
    }
    const std::size_t next = m_position + 1;
    if (!m_is_place_shown) {
        m_is_place_shown = true;
        if (show_place(next) == Scroll_result::scrolled) {
            m_hold_s = scroll_hold_s;
            return Recap_state::shown;
        }
    }
    m_is_place_shown = false;
    m_hold_s         = m_recording->has_report(next) ? report_hold_s : move_hold_s;
    show(next, Step_kind::next);
    return Recap_state::shown;
}

void Turn_recap::play()
{
    if (!is_open() || m_is_holding || m_is_playing) {
        return;
    }
    if (m_position == get_end()) {
        show(0, Step_kind::jump);
    }
    m_is_playing     = true;
    m_is_place_shown = false;
    m_hold_s         = 0.0;
    m_last_time_s.reset();
}

void Turn_recap::pause()
{
    m_is_playing = false;
}

void Turn_recap::go_to(const std::size_t position)
{
    pause();
    if (is_open() && !m_is_holding) {
        const std::size_t target = std::min(position, get_end());
        static_cast<void>(show_place(target));
        show(target, Step_kind::jump);
    }
}

void Turn_recap::step(const Search_direction direction)
{
    pause();
    if (!is_open() || m_is_holding) {
        return;
    }
    if (direction == Search_direction::previous) {
        go_to(m_position - std::min<std::size_t>(m_position, 1));
    } else if (m_position < get_end()) {
        static_cast<void>(show_place(m_position + 1));
        show(m_position + 1, Step_kind::next);
    }
}

auto Turn_recap::show_place(const std::size_t position) -> Scroll_result
{
    const std::optional<Tile_coordinate> location = m_recording->get_location(position);
    return (location.has_value() && m_place_handler) ? m_place_handler(location.value()) : Scroll_result::was_in_view;
}

void Turn_recap::show(const std::size_t position, const Step_kind kind)
{
    m_position = position;
    m_recording->get_view(position, m_view);
    show_view(kind);
}

void Turn_recap::show_view(const Step_kind kind)
{
    const Unit* const unit = m_view.find_own_unit(m_selected_unit);
    if (unit != nullptr) {
        m_selected_hex = unit->location;
    } else {
        m_selected_unit = no_unit_id;
    }
    if (has_step_handler()) {
        make_view_step(m_view, m_step);
        notify_step(m_step, kind);
    }
    notify(Control_change::view);
}

void Turn_recap::set_selection(const std::optional<Tile_coordinate> position, const unit_id_t unit)
{
    m_selected_hex  = position;
    m_selected_unit = unit;
    notify(Control_change::selection);
}

void Turn_recap::select_hex(const Tile_coordinate position)
{
    if (is_open()) {
        set_selection(position, find_next_unit(*m_tiles, m_view, position, m_selected_unit));
    }
}

void Turn_recap::select_unit(const unit_id_t unit)
{
    const Unit* const shown_unit = is_open() ? m_view.find_own_unit(unit) : nullptr;
    if (shown_unit != nullptr) {
        set_selection(shown_unit->location, unit);
    }
}

void Turn_recap::go_to_report(const Report& report)
{
    if (report.position.has_value()) {
        go_to(report.position.value());
    }
}

auto Turn_recap::is_open() const -> bool
{
    return m_is_holding || (m_recording != nullptr);
}

auto Turn_recap::is_holding() const -> bool
{
    return m_is_holding;
}

auto Turn_recap::is_playing() const -> bool
{
    return m_is_playing;
}

auto Turn_recap::get_position() const -> std::size_t
{
    return m_position;
}

auto Turn_recap::get_end() const -> std::size_t
{
    return (m_recording != nullptr) ? m_recording->get_end() : 0;
}

auto Turn_recap::get_view() const -> const Player_view*
{
    return is_open() ? &m_view : nullptr;
}

auto Turn_recap::get_tiles() const -> const std::shared_ptr<const Tiles>&
{
    return m_tiles;
}

auto Turn_recap::get_selected_hex() const -> std::optional<Tile_coordinate>
{
    return m_selected_hex;
}

auto Turn_recap::get_selected_unit() const -> const Unit*
{
    return is_open() ? m_view.find_own_unit(m_selected_unit) : nullptr;
}

auto Turn_recap::get_neighbors() const -> std::span<const Neighbor_hex>
{
    return {};
}

auto Turn_recap::get_move_to_path() const -> std::span<const Tile_coordinate>
{
    return {};
}

auto Turn_recap::get_fire_range() const -> const Fire_range*
{
    return nullptr;
}

auto Turn_recap::get_move_area() const -> const Move_area*
{
    return nullptr;
}

auto Turn_recap::get_reports() const -> const Report_log&
{
    return m_reports;
}

} // namespace power_deluxe
