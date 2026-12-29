#include "replay_control.hpp"

#include "full_view.hpp"
#include "game_recording.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <limits>
#include <utility>

namespace power_deluxe {

namespace {

constexpr std::size_t max_report_distance = 300; // in commands; after a jump the reports go back this far
constexpr std::size_t max_shown_steps     = 64;  // of a way of many commands the map shows this many one by one
constexpr std::size_t live_index_step     = 256; // commands of a live game that the timeline takes in one update()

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
    return Replay_index_entry{.turn = state.turn, .current_player = state.current_player};
}

[[nodiscard]] auto is_in_same(const Replay_unit unit, const Replay_index_entry& lhs, const Replay_index_entry& rhs) -> bool
{
    switch (unit) {
        case Replay_unit::player: return (lhs.turn == rhs.turn) && (lhs.current_player == rhs.current_player);
        case Replay_unit::turn:   return lhs.turn == rhs.turn;
        default:                  return false;
    }
}

// Of notes or messages, which are in the order of their positions
template <typename T>
[[nodiscard]] auto find_first_at(const std::vector<T>& texts, const std::size_t position) -> std::size_t
{
    return static_cast<std::size_t>(
        std::lower_bound(texts.begin(), texts.end(), position, [](const T& text, const std::size_t value) -> bool { return text.position < value; }) - texts.begin()
    );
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

Replay_control::Replay_control() = default;

Replay_control::~Replay_control() noexcept = default;

void Replay_control::open(std::shared_ptr<const Tiles> tiles, std::shared_ptr<const Game_recording> recording, const Replay_source source)
{
    close();
    m_tiles     = std::move(tiles);
    m_recording = std::move(recording);
    m_source    = source;
    m_replay.emplace(*m_tiles, *m_recording);
    if (!m_replay.value().has_game()) {
        return;
    }
    // Nothing ahead is kept for a jump: it only walks to the end once
    const Replay_settings index_settings{.keyframe_interval = std::numeric_limits<std::size_t>::max() / 4, .max_keyframe_count = 2};
    m_index_replay.emplace(*m_tiles, *m_recording, index_settings);
    extend_index((source == Replay_source::file) ? std::numeric_limits<std::size_t>::max() : live_index_step);
    add_texts_up_to(0);
    m_report_view.players.clear();
    for (const Recorded_player& player : m_recording->header.players) {
        m_report_view.players.push_back(Public_player{.name = player.name});
    }
    update_view(Step_kind::jump);
}

void Replay_control::close()
{
    m_replay.reset();
    m_index_replay.reset();
    m_is_index_behind = false;
    m_timeline.clear();
    m_recording.reset();
    m_tiles.reset();
    m_source            = Replay_source::live;
    m_is_scrubbing      = false;
    m_has_stale_reports = false;
    m_note_cursor       = 0;
    m_message_cursor    = 0;
    m_speed       = Replay_speed::commands_4;
    m_view_player = no_player;
    m_is_playing  = false;
    m_last_time_s.reset();
    m_due_count   = 0.0;
    m_reports.clear();
    m_selected_hex.reset();
    m_selected_unit = no_unit_id;
}

void Replay_control::on_recording_grew()
{
    if (is_open()) {
        m_is_index_behind = true;
        add_texts_up_to(get_position());
    }
}

void Replay_control::update(const double time_s)
{
    if (m_is_index_behind) {
        extend_index(live_index_step);
    }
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
        move_to(get_position() + count, Step_kind::next);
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
    rebuild(get_position(), Step_kind::jump);
    update_view(Step_kind::jump);
}

void Replay_control::go_to(const std::size_t position)
{
    if (is_open()) {
        move_to(position, Step_kind::jump);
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
        const std::size_t target = find_next_start(unit);
        if (target != position) {
            walk_to(target, Step_kind::next);
            update_view(Step_kind::next);
        }
        return;
    }
    if (position == 0) {
        return;
    }
    // To the beginning of the turn of the player or of all; from there to the one before it
    const std::span<const Replay_index_entry> index  = m_replay.value().get_index();
    std::size_t                               target = position - 1;
    while ((target > 0) && is_in_same(unit, index[target - 1], index[target])) {
        --target;
    }
    move_to(target, Step_kind::jump);
}

// Where the next command, turn of a player or turn begins, or the end
auto Replay_control::find_next_start(const Replay_unit unit) -> std::size_t
{
    const std::size_t end = get_end();
    if (get_position() == end) {
        return end;
    }
    const Replay_index_entry start = get_moment(m_replay.value().get_state());
    for (std::size_t next = get_position() + 1; next < end; ++next) {
        while ((get_index_end() <= next) && m_is_index_behind) {
            extend_index(live_index_step);
        }
        const Replay_index_entry* const entry = get_index_entry(next);
        if ((entry == nullptr) || !is_in_same(unit, start, *entry)) {
            return next; // nullptr: the recording ends there with an error
        }
    }
    return end;
}

void Replay_control::jump(const Replay_marker marker, const Search_direction direction)
{
    pause();
    if (!is_open()) {
        return;
    }
    const std::optional<std::size_t> position = m_timeline.find_marker(marker, get_position(), direction);
    if (position.has_value()) {
        move_to(position.value(), Step_kind::jump);
    }
}

void Replay_control::begin_scrub()
{
    pause();
    m_is_scrubbing = is_open();
}

void Replay_control::scrub_to(const std::size_t position)
{
    if (!m_is_scrubbing) {
        return;
    }
    const std::size_t target = std::min(position, get_end());
    if (target == get_position()) {
        return;
    }
    static_cast<void>(m_replay.value().go_to(target)); // the reports of the span wait for the end of the drag
    if (!m_has_stale_reports) {
        m_has_stale_reports = true;
        m_reports.clear();
    }
    update_view(Step_kind::jump);
}

void Replay_control::end_scrub()
{
    if (!m_is_scrubbing) {
        return;
    }
    m_is_scrubbing = false;
    if (m_has_stale_reports) {
        rebuild(get_position(), Step_kind::jump);
        update_view(Step_kind::jump);
    }
}

void Replay_control::go_to_report(const Report& report)
{
    pause();
    if (report.position.has_value()) {
        go_to(report.position.value());
    }
}

void Replay_control::move_to(const std::size_t position, const Step_kind kind)
{
    const std::size_t target = std::min(position, get_end());
    if (target == get_position()) {
        return;
    }
    const bool is_near = (target > get_position()) && ((target - get_position()) <= max_report_distance);
    if (is_near) {
        walk_to(target, kind);
    } else {
        rebuild(target, kind);
    }
    update_view(kind);
}

void Replay_control::walk_to(const std::size_t position, const Step_kind kind)
{
    Replay& replay = m_replay.value();
    while (replay.get_position() < position) {
        const std::size_t next = replay.get_position() + 1;
        if (replay.go_to(next) != next) {
            return; // the replay ends here with an error
        }
        add_reports();
        add_texts_up_to(replay.get_position());
        const std::size_t left_count = position - next;
        if ((kind == Step_kind::next) && (left_count <= max_shown_steps)) {
            show_step((left_count == max_shown_steps) ? Step_kind::jump : Step_kind::next);
        }
    }
}

void Replay_control::show_step(const Step_kind kind)
{
    if (has_step_handler()) {
        const Replay& replay = m_replay.value();
        make_view_step(*m_tiles, replay.get_state(), m_view_player, replay.get_events(), m_vision, m_step);
        notify_step(m_step, kind);
    }
}

void Replay_control::rebuild(const std::size_t position, const Step_kind kind)
{
    ++m_report_build_count;
    m_has_stale_reports = false;
    m_reports.clear();
    const std::size_t start = position - std::min(position, max_report_distance);
    static_cast<void>(m_replay.value().go_to(start));
    m_note_cursor    = find_first_at(m_recording->notes,    start);
    m_message_cursor = find_first_at(m_recording->messages, start);
    add_texts_up_to(start);
    walk_to(position, kind);
}

void Replay_control::add_texts_up_to(const std::size_t position)
{
    const std::vector<Recorded_note>&    notes    = m_recording->notes;
    const std::vector<Recorded_message>& messages = m_recording->messages;
    const Game_state&                    state    = m_replay.value().get_state();
    const auto get_name = [this](const int player) -> const std::string& { return m_recording->header.players[static_cast<std::size_t>(player)].name; };
    const auto add      = [this, &state](std::string&& text, const std::size_t text_position) -> void {
        m_reports.add(
            Report{.turn = state.turn, .player = state.current_player, .tone = Report_tone::note, .text = std::move(text), .position = text_position}
        );
    };
    for (;;) {
        const bool has_note    = (m_note_cursor    < notes   .size()) && (notes   [m_note_cursor   ].position <= position);
        const bool has_message = (m_message_cursor < messages.size()) && (messages[m_message_cursor].position <= position);
        if (has_note && (!has_message || (notes[m_note_cursor].position <= messages[m_message_cursor].position))) {
            const Recorded_note& note = notes[m_note_cursor++];
            if (m_view_player == no_player) { // a player does not read the notes of the others
                add(fmt::format("{} wrote: {}", get_name(note.player), note.text), note.position);
            }
        } else if (has_message) {
            const Recorded_message& message = messages[m_message_cursor++];
            if ((m_view_player == no_player) || is_message_of(message, m_view_player)) {
                add(
                    fmt::format("{} to {}: {}", get_name(message.player), (message.receiver == no_player) ? std::string{"all"} : get_name(message.receiver), message.text),
                    message.position
                );
            }
        } else {
            return;
        }
    }
}

void Replay_control::extend_index(const std::size_t count)
{
    if (!m_index_replay.has_value()) {
        return;
    }
    Replay&           replay   = m_index_replay.value();
    const std::size_t position = replay.get_position();
    if (position < replay.get_end()) {
        static_cast<void>(replay.go_to((count > (replay.get_end() - position)) ? replay.get_end() : (position + count)));
        m_timeline.add(replay.get_index());
    }
    m_is_index_behind = replay.get_position() < replay.get_end();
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
    m_report_view.current_player = state.current_player;
    m_report_view.player_counts.clear();
    if (state.winner != no_player) {
        count_players(*m_tiles, state, m_report_view.player_counts);
    }
    m_report_view.known_terrain.city_names = (m_view_player == no_player) ? state.city_names : state.known_terrain[static_cast<std::size_t>(m_view_player)].city_names;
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
            Report report = make_report(*m_tiles, m_report_view, known_event.value());
            report.position = m_replay.value().get_position();
            m_reports.add(std::move(report));
        }
    }
}

void Replay_control::update_view(const Step_kind kind)
{
    if (kind == Step_kind::jump) {
        show_step(kind);
    }
    const Replay& replay = m_replay.value();
    if (m_view_player == no_player) {
        make_full_view(*m_tiles, replay.get_state(), replay.get_events(), m_view);
    } else {
        make_player_view(*m_tiles, replay.get_state(), m_view_player, replay.get_events(), m_view);
    }
    count_players(*m_tiles, replay.get_state(), m_player_counts);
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
        set_selection(position, find_next_unit(*m_tiles, m_view, position, m_selected_unit));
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

auto Replay_control::get_tiles() const -> const std::shared_ptr<const Tiles>&
{
    return m_tiles;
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

auto Replay_control::is_scrubbing() const -> bool
{
    return m_is_scrubbing;
}

auto Replay_control::get_source() const -> Replay_source
{
    return m_source;
}

auto Replay_control::get_recording() const -> const Game_recording*
{
    return m_recording.get();
}

auto Replay_control::get_timeline() -> Replay_timeline&
{
    return m_timeline;
}

auto Replay_control::get_index_end() const -> std::size_t
{
    return m_timeline.get_count();
}

auto Replay_control::get_index_entry(const std::size_t command) const -> const Replay_index_entry*
{
    if (!m_index_replay.has_value()) {
        return nullptr;
    }
    const std::span<const Replay_index_entry> index = m_index_replay.value().get_index();
    return (command < index.size()) ? &index[command] : nullptr;
}

auto Replay_control::get_report_build_count() const -> int
{
    return m_report_build_count;
}

auto Replay_control::get_player_counts() const -> std::span<const Player_count>
{
    return m_player_counts;
}

auto Replay_control::get_fire_range() const -> const Fire_range*
{
    return nullptr;
}

auto Replay_control::get_move_area() const -> const Move_area*
{
    return nullptr;
}

auto Replay_control::get_reports() const -> const Report_log&
{
    return m_reports;
}

} // namespace power_deluxe
