#include "replay_control.hpp"

#include "full_view.hpp"
#include "game_recording.hpp"

#include <algorithm>
#include <utility>

namespace hextiles {

namespace {

constexpr std::size_t max_report_distance = 300; // in commands; after a jump the reports go back this far

[[nodiscard]] auto get_commands_per_second(const Replay_speed speed) -> double
{
    switch (speed) {
        case Replay_speed::commands_1:  return 1.0;
        case Replay_speed::commands_4:  return 4.0;
        case Replay_speed::commands_16: return 16.0;
        default:                        return 64.0;
    }
}

[[nodiscard]] auto get_moment(const Game_state& state) -> Replay_index_entry
{
    return Replay_index_entry{.turn = state.turn, .round = state.round, .current_player = state.current_player};
}

[[nodiscard]] auto is_in_same(const Replay_unit unit, const Replay_index_entry& lhs, const Replay_index_entry& rhs) -> bool
{
    switch (unit) {
        case Replay_unit::round: return (lhs.turn == rhs.turn) && (lhs.round == rhs.round) && (lhs.current_player == rhs.current_player);
        case Replay_unit::turn:  return lhs.turn == rhs.turn;
        default:                 return false;
    }
}

}

auto c_str(const Replay_speed speed) -> const char*
{
    switch (speed) {
        case Replay_speed::commands_1:  return "1 per second";
        case Replay_speed::commands_4:  return "4 per second";
        case Replay_speed::commands_16: return "16 per second";
        case Replay_speed::commands_64: return "64 per second";
        case Replay_speed::unlimited:   return "As they come";
        default:                        return "?";
    }
}

Replay_control::Replay_control(const Tiles& tiles)
    : m_tiles{tiles}
{
}

void Replay_control::open(std::shared_ptr<const Game_recording> recording)
{
    close();
    m_recording = std::move(recording);
    m_replay.emplace(m_tiles, *m_recording);
    if (!m_replay.value().has_game()) {
        return;
    }
    m_report_view.players.clear();
    for (const Recorded_player& player : m_recording->header.players) {
        m_report_view.players.push_back(Public_player{.name = player.name});
    }
    update_view();
}

void Replay_control::close()
{
    m_replay.reset();
    m_recording.reset();
    m_speed       = Replay_speed::commands_4;
    m_view_player = no_player;
    m_is_playing  = false;
    m_last_time_s.reset();
    m_due_count   = 0.0;
    m_reports.clear();
    m_selected_hex.reset();
    m_selected_unit = no_unit_id;
}

void Replay_control::update(const double time_s)
{
    if (!m_is_playing) {
        return;
    }
    const double elapsed_s = m_last_time_s.has_value() ? std::max(0.0, time_s - m_last_time_s.value()) : 0.0;
    m_last_time_s = time_s;

    const std::size_t waiting_count = get_end() - get_position();
    std::size_t       count         = waiting_count;
    if (m_speed != Replay_speed::unlimited) {
        m_due_count += elapsed_s * get_commands_per_second(m_speed);
        count        = std::min(waiting_count, static_cast<std::size_t>(m_due_count));
        m_due_count -= static_cast<double>(count);
        if (count == waiting_count) {
            m_due_count = std::min(m_due_count, 1.0); // the time spent at the end brings no burst later
        }
    }
    if (count > 0) {
        move_to(get_position() + count);
    }
    if (is_finished()) {
        pause();
    }
}

void Replay_control::play()
{
    if (is_open() && !is_finished() && !m_is_playing) {
        m_is_playing = true;
        m_due_count  = 0.0;
        m_last_time_s.reset();
    }
}

void Replay_control::pause()
{
    m_is_playing = false;
}

void Replay_control::set_speed(const Replay_speed speed)
{
    m_speed     = speed;
    m_due_count = 0.0;
}

void Replay_control::set_view_player(const int player)
{
    const bool is_player = (player >= 0) && (player < static_cast<int>(m_report_view.players.size()));
    if (!is_open() || ((player != no_player) && !is_player) || (player == m_view_player)) {
        return;
    }
    m_view_player = player;
    rebuild(get_position());
    update_view();
}

void Replay_control::go_to(const std::size_t position)
{
    if (is_open()) {
        move_to(position);
    }
}

void Replay_control::go_live()
{
    go_to(get_end());
    play();
}

void Replay_control::step(const Replay_unit unit, const Search_direction direction)
{
    pause();
    if (!is_open()) {
        return;
    }
    const std::size_t position = get_position();
    if (direction == Search_direction::next) {
        const Replay_index_entry start = get_moment(m_replay.value().get_state());
        std::size_t              next  = position;
        while (next < get_end()) {
            ++next;
            walk_to(next);
            if (!is_in_same(unit, start, get_moment(m_replay.value().get_state()))) {
                break;
            }
        }
        if (next != position) {
            update_view();
        }
        return;
    }
    if (position == 0) {
        return;
    }
    // To the beginning of the round or turn; from there to the one before it
    const std::span<const Replay_index_entry> index  = m_replay.value().get_index();
    std::size_t                               target = position - 1;
    while ((target > 0) && is_in_same(unit, index[target - 1], index[target])) {
        --target;
    }
    move_to(target);
}

void Replay_control::move_to(const std::size_t position)
{
    const std::size_t target = std::min(position, get_end());
    if (target == get_position()) {
        return;
    }
    const bool is_near = (target > get_position()) && ((target - get_position()) <= max_report_distance);
    if (is_near) {
        walk_to(target);
    } else {
        rebuild(target);
    }
    update_view();
}

void Replay_control::walk_to(const std::size_t position)
{
    Replay& replay = m_replay.value();
    while (replay.get_position() < position) {
        const std::size_t next = replay.get_position() + 1;
        if (replay.go_to(next) != next) {
            return; // the replay ends here with an error
        }
        add_reports();
    }
}

void Replay_control::rebuild(const std::size_t position)
{
    m_reports.clear();
    static_cast<void>(m_replay.value().go_to(position - std::min(position, max_report_distance)));
    walk_to(position);
}

void Replay_control::add_reports()
{
    const std::span<const Game_event> events = m_replay.value().get_events();
    if (events.empty()) {
        return;
    }
    const Game_state& state = m_replay.value().get_state();
    m_report_view.player         = m_view_player;
    m_report_view.turn           = state.turn;
    m_report_view.round          = state.round;
    m_report_view.current_player = state.current_player;
    m_report_view.own_units.clear();
    for (const Unit& unit : state.units) {
        if ((m_view_player == no_player) || (unit.player == m_view_player)) {
            m_report_view.own_units.push_back(unit);
        }
    }
    for (const Game_event& event : events) {
        const std::optional<Known_event> known_event = (m_view_player == no_player)
            ? std::optional<Known_event>{make_full_event(event)}
            : reduce_event(event, m_view_player);
        if (known_event.has_value()) {
            m_reports.add(make_report(m_tiles, m_report_view, known_event.value()));
        }
    }
}

void Replay_control::update_view()
{
    const Replay& replay = m_replay.value();
    if (m_view_player == no_player) {
        make_full_view(replay.get_state(), replay.get_events(), m_view);
    } else {
        make_player_view(m_tiles, replay.get_state(), m_view_player, replay.get_events(), m_view);
    }
    const Unit* const unit = m_view.find_own_unit(m_selected_unit);
    if (unit != nullptr) {
        m_selected_hex = unit->location;
    } else {
        m_selected_unit = no_unit_id;
    }
    notify(Control_change::view);
}

void Replay_control::set_selection(const std::optional<Tile_coordinate> position, const unit_id_t unit)
{
    m_selected_hex  = position;
    m_selected_unit = unit;
    notify(Control_change::selection);
}

void Replay_control::select_hex(const Tile_coordinate position)
{
    if (is_open()) {
        set_selection(position, find_next_unit(m_tiles, m_view, position, m_selected_unit));
    }
}

void Replay_control::select_unit(const unit_id_t unit)
{
    const Unit* const shown_unit = is_open() ? m_view.find_own_unit(unit) : nullptr;
    if (shown_unit != nullptr) {
        set_selection(shown_unit->location, unit);
    }
}

auto Replay_control::is_open() const -> bool
{
    return m_replay.has_value() && m_replay.value().has_game();
}

auto Replay_control::is_playing() const -> bool
{
    return m_is_playing;
}

auto Replay_control::is_finished() const -> bool
{
    return is_open() && (get_position() == get_end()) && ((m_replay.value().get_state().winner != no_player) || !get_error().empty());
}

auto Replay_control::get_position() const -> std::size_t
{
    return is_open() ? m_replay.value().get_position() : 0;
}

auto Replay_control::get_end() const -> std::size_t
{
    return is_open() ? m_replay.value().get_end() : 0;
}

auto Replay_control::get_speed() const -> Replay_speed
{
    return m_speed;
}

auto Replay_control::get_view_player() const -> int
{
    return m_view_player;
}

auto Replay_control::get_error() const -> const std::string&
{
    static const std::string no_error;
    return m_replay.has_value() ? m_replay.value().get_error() : no_error;
}

auto Replay_control::get_view() const -> const Player_view*
{
    return is_open() ? &m_view : nullptr;
}

auto Replay_control::get_selected_hex() const -> std::optional<Tile_coordinate>
{
    return m_selected_hex;
}

auto Replay_control::get_selected_unit() const -> const Unit*
{
    return is_open() ? m_view.find_own_unit(m_selected_unit) : nullptr;
}

auto Replay_control::get_neighbors() const -> std::span<const Neighbor_hex>
{
    return {};
}

auto Replay_control::get_move_to_path() const -> std::span<const Tile_coordinate>
{
    return {};
}

auto Replay_control::get_reports() const -> const Report_log&
{
    return m_reports;
}

} // namespace hextiles
