#pragma once

#include <cstdint>

namespace editor {

// Playback time (doc/editor/editor.md "Scene playback"): nanoseconds where it is stored, seconds for samplers, UI and MCP.
[[nodiscard]] auto to_playback_ns     (float seconds) -> int64_t;
[[nodiscard]] auto to_playback_seconds(int64_t time_ns) -> float;

// What one frame adds to the playhead: the frame advance times the speed, rounded to a nanosecond.
[[nodiscard]] auto get_playback_step_ns(int64_t advance_ns, float speed) -> int64_t;

// The time a looping playhead that left [start, end] continues at; the range is not empty.
[[nodiscard]] auto wrap_playback_time(int64_t time_ns, int64_t start_ns, int64_t end_ns) -> int64_t;

} // namespace editor
