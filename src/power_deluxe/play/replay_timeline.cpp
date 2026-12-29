#include "replay_timeline.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

[[nodiscard]] auto has_marker(const Replay_index_entry& entry, const Replay_marker marker) -> bool
{
    switch (marker) {
        case Replay_marker::battle:      return entry.has_event(Event_type::attack) || entry.has_event(Event_type::ranged_attack);
        case Replay_marker::capture:     return entry.has_event(Event_type::city_captured);
        case Replay_marker::elimination: return entry.has_event(Event_type::player_eliminated);
        default:                         return false;
    }
}

}

auto c_str(const Replay_marker marker) -> const char*
{
    switch (marker) {
        case Replay_marker::battle:      return "battle";
        case Replay_marker::capture:     return "capture";
        case Replay_marker::elimination: return "elimination";
        default:                         return "?";
    }
}

void Replay_timeline::clear()
{
    m_count = 0;
    m_segments.clear();
    m_turn_starts.clear();
    for (std::vector<std::size_t>& markers : m_markers) {
        markers.clear();
    }
    m_columns.clear();
    m_columns_width = -1;
}

void Replay_timeline::add(const std::span<const Replay_index_entry> index)
{
    if (index.size() < m_count) {
        clear();
    }
    for (std::size_t i = m_count; i < index.size(); ++i) {
        const Replay_index_entry& entry = index[i];
        if (m_segments.empty() || (m_segments.back().player != entry.current_player) || (m_segments.back().turn != entry.turn)) {
            m_segments.push_back(Segment{.begin = i, .end = i + 1, .player = entry.current_player, .turn = entry.turn});
        } else {
            m_segments.back().end = i + 1;
        }
        if (m_turn_starts.empty() || (index[m_turn_starts.back()].turn != entry.turn)) {
            m_turn_starts.push_back(i);
        }
        for (int marker = 0; marker < replay_marker_count; ++marker) {
            if (has_marker(entry, static_cast<Replay_marker>(marker))) {
                m_markers[marker].push_back(i);
            }
        }
    }
    m_count = index.size();
}

auto Replay_timeline::get_count() const -> std::size_t
{
    return m_count;
}

auto Replay_timeline::get_markers(const Replay_marker marker) const -> std::span<const std::size_t>
{
    return m_markers[static_cast<int>(marker)];
}

auto Replay_timeline::find_marker(const Replay_marker marker, const std::size_t position, const Search_direction direction) const -> std::optional<std::size_t>
{
    const std::vector<std::size_t>& commands = m_markers[static_cast<int>(marker)];
    if (direction == Search_direction::next) {
        const std::vector<std::size_t>::const_iterator i = std::lower_bound(commands.begin(), commands.end(), position);
        return (i != commands.end()) ? std::optional<std::size_t>{*i + 1} : std::nullopt;
    }
    if (position < 2) {
        return std::nullopt;
    }
    const std::vector<std::size_t>::const_iterator i = std::lower_bound(commands.begin(), commands.end(), position - 1);
    return (i != commands.begin()) ? std::optional<std::size_t>{*(i - 1) + 1} : std::nullopt;
}

auto Replay_timeline::get_columns(const int width, const std::size_t end) -> std::span<const Timeline_column>
{
    if ((width == m_columns_width) && (end == m_columns_end) && (m_count == m_columns_count)) {
        return m_columns;
    }
    m_columns_width = width;
    m_columns_end   = end;
    m_columns_count = m_count;
    ++m_build_count;
    m_columns.assign(static_cast<std::size_t>(std::max(width, 0)), Timeline_column{});
    if ((width <= 0) || (end == 0)) {
        return m_columns;
    }
    const auto column_of = [width, end](const std::size_t command) -> std::size_t {
        return std::min(static_cast<std::size_t>(width) - 1, (command * static_cast<std::size_t>(width)) / end);
    };
    for (const Segment& segment : m_segments) {
        const std::size_t last = column_of(segment.end - 1);
        for (std::size_t column = column_of(segment.begin); column <= last; ++column) {
            m_columns[column].player = static_cast<int8_t>(segment.player);
        }
    }
    for (const std::size_t command : m_turn_starts) {
        m_columns[column_of(command)].is_turn_start = true;
    }
    for (int marker = 0; marker < replay_marker_count; ++marker) {
        for (const std::size_t command : m_markers[marker]) {
            m_columns[column_of(command)].marker_mask |= static_cast<uint8_t>(1u << marker);
        }
    }
    return m_columns;
}

auto Replay_timeline::get_build_count() const -> int
{
    return m_build_count;
}

} // namespace power_deluxe
