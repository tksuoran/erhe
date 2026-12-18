#include "replay.hpp"

#include "definition_hash.hpp"
#include "game_recording.hpp"
#include "game_rules.hpp"
#include "game_setup.hpp"
#include "state_hash.hpp"
#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>

namespace hextiles {

auto find_header_error(const Tiles& tiles, const Recording_header& header) -> std::optional<std::string>
{
    if (header.rules_version != rules_version) {
        return fmt::format("The recording has version {} of the rules, this program version {}", header.rules_version, rules_version);
    }
    const uint64_t definition_hash = get_definition_hash(tiles);
    if (header.definition_hash != definition_hash) {
        return fmt::format(
            "The recording has the unit and terrain definitions {:016x}, this program {:016x}", header.definition_hash, definition_hash
        );
    }
    bool has_only_terrain_tiles = true;
    header.map.for_each_tile(
        [&tiles, &header, &has_only_terrain_tiles](const Tile_coordinate position) -> void {
            has_only_terrain_tiles = has_only_terrain_tiles && tiles.is_terrain_tile(header.map.get_terrain_tile(position));
        }
    );
    if (!has_only_terrain_tiles) {
        return "The map of the recording has a terrain that does not exist";
    }
    return {};
}

auto Replay_index_entry::has_event(const Event_type type) const -> bool
{
    return (event_types & (1u << static_cast<uint32_t>(type))) != 0u;
}

Replay::Replay(const Tiles& tiles, const Game_recording& recording, const Replay_settings& settings)
    : m_tiles             {tiles}
    , m_recording         {recording}
    , m_keyframe_interval {settings.keyframe_interval}
    , m_max_keyframe_count{settings.max_keyframe_count}
{
    const Recording_header&          header       = recording.header;
    const std::optional<std::string> header_error = find_header_error(tiles, header);
    if (header_error.has_value()) {
        fail(header_error.value());
        return;
    }
    std::vector<std::string> player_names;
    for (const Recorded_player& player : header.players) {
        player_names.push_back(player.name);
    }
    const Setup_result result = create_game(tiles, header.map, header.parameters, player_names, m_state);
    if (result != Setup_result::ok) {
        fail(fmt::format("The game of the recording can not be created: {}", c_str(result)));
        return;
    }
    start();
}

Replay::Replay(const Tiles& tiles, const Game_recording& recording, const Game_state& start_state, const Replay_settings& settings)
    : m_tiles             {tiles}
    , m_recording         {recording}
    , m_keyframe_interval {settings.keyframe_interval}
    , m_max_keyframe_count{settings.max_keyframe_count}
    , m_state             {start_state}
{
    start();
}

void Replay::start()
{
    ERHE_VERIFY(m_keyframe_interval > 0);
    ERHE_VERIFY(m_max_keyframe_count >= 2);
    add_keyframe();
}

auto Replay::go_to(const std::size_t position) -> std::size_t
{
    if (!has_game()) {
        return m_position;
    }
    Step_result last_step = Step_result::ok;
    for (;;) {
        const std::size_t target            = std::min(position, get_end()); // a failed step moves the end
        const std::size_t keyframe_position = get_keyframe_position(target);
        if ((last_step == Step_result::failed) || (target < m_position) || (keyframe_position > m_position)) {
            load_keyframe(keyframe_position);
        }
        last_step = Step_result::ok;
        while ((m_position < target) && (last_step == Step_result::ok)) {
            last_step = step();
        }
        if (last_step == Step_result::ok) {
            return m_position;
        }
    }
}

auto Replay::has_game() const -> bool
{
    return !m_keyframes.empty();
}

auto Replay::get_position() const -> std::size_t
{
    return m_position;
}

auto Replay::get_end() const -> std::size_t
{
    return m_failed_position.value_or(m_recording.commands.size());
}

auto Replay::get_state() const -> const Game_state&
{
    return m_state;
}

auto Replay::get_events() const -> std::span<const Game_event>
{
    return (m_position > 0) ? std::span<const Game_event>{m_recording.commands[m_position - 1].events} : std::span<const Game_event>{};
}

auto Replay::get_index() const -> std::span<const Replay_index_entry>
{
    return m_index;
}

auto Replay::get_error() const -> const std::string&
{
    return m_error;
}

auto Replay::get_keyframe_position(const std::size_t position) const -> std::size_t
{
    return std::min(position / m_keyframe_interval, m_keyframes.size() - 1) * m_keyframe_interval;
}

void Replay::load_keyframe(const std::size_t position)
{
    m_state    = *m_keyframes[position / m_keyframe_interval];
    m_position = position;
}

void Replay::add_keyframe()
{
    if (m_keyframes.size() == m_max_keyframe_count) {
        // Every second one stays
        std::size_t kept_count = 0;
        for (std::size_t i = 0; i < m_keyframes.size(); i += 2) {
            m_keyframes[kept_count++] = std::move(m_keyframes[i]);
        }
        m_keyframes.resize(kept_count);
        m_keyframe_interval *= 2;
    }
    if (m_position == (m_keyframes.size() * m_keyframe_interval)) {
        m_keyframes.push_back(std::make_unique<Game_state>(m_state));
    }
}

auto Replay::step() -> Step_result
{
    const Recorded_command& recorded = m_recording.commands[m_position];
    Replay_index_entry      entry{.turn = m_state.turn, .round = m_state.round, .current_player = m_state.current_player};

    const Command_result result = execute(m_tiles, m_state, recorded.player, recorded.command, m_events);
    if (result != Command_result::ok) {
        fail(fmt::format("the rules refuse it: {}", c_str(result)));
        return Step_result::failed;
    }
    if (m_events != recorded.events) {
        fail("it causes other events than in the recording");
        return Step_result::failed;
    }
    if (recorded.state_hash.has_value() && (recorded.state_hash.value() != get_state_hash(m_state))) {
        fail("the game after it, at the end of a turn, is not the one of the recording");
        return Step_result::failed;
    }

    if (m_position == m_index.size()) {
        for (const Game_event& event : m_events) {
            entry.event_types |= 1u << static_cast<uint32_t>(event.type);
        }
        m_index.push_back(entry);
    }
    ++m_position;
    if (m_position == (m_keyframes.size() * m_keyframe_interval)) {
        add_keyframe();
    }
    return Step_result::ok;
}

void Replay::fail(const std::string& reason)
{
    m_failed_position = m_position;
    if (!has_game()) {
        m_error = reason;
        return;
    }
    m_index.resize(std::min(m_index.size(), m_position)); // shorter when the definitions changed during the replay
    m_error = fmt::format("The replay ends before command {} of {}: {}", m_position + 1, m_recording.commands.size(), reason);
}

} // namespace hextiles
