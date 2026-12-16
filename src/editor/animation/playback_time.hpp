#pragma once

#include <compare>
#include <cstdint>

namespace editor {

// Playback time (doc/editor/editor.md "Scene playback"): nanoseconds where it is added up, seconds for samplers, UI and MCP.
[[nodiscard]] auto to_playback_ns     (float seconds) -> int64_t;
[[nodiscard]] auto to_playback_seconds(int64_t time_ns) -> float;

// One time in both forms. The seconds a time is made from stay what they were, whatever the nanoseconds round to.
class Playback_time
{
public:
    int64_t ns     {0};
    float   seconds{0.0f};

    [[nodiscard]] auto operator<=>(const Playback_time&) const -> std::partial_ordering = default;
};

[[nodiscard]] auto make_playback_time(float seconds) -> Playback_time;

// The time a playhead got to in nanoseconds, limited to the range; at an end of the range it is that end.
[[nodiscard]] auto make_playback_time(int64_t time_ns, const Playback_time& start, const Playback_time& end) -> Playback_time;

// What one frame adds to the playhead: the frame advance times the speed, rounded to a nanosecond.
[[nodiscard]] auto get_playback_step_ns(int64_t advance_ns, float speed) -> int64_t;

// The time a looping playhead that left [start, end] continues at; the range is not empty.
[[nodiscard]] auto wrap_playback_time(int64_t time_ns, int64_t start_ns, int64_t end_ns) -> int64_t;

} // namespace editor
