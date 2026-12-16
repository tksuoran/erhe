#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace editor {

// Frames of a frame rate (doc/editor/editor.md "Frames"): frame = time * frame_rate, and the time of frame n is
// n / frame_rate computed in double and then made a float, so stepping from frame to frame never drifts.

// The whole frame nearest to the time.
[[nodiscard]] auto get_nearest_frame(float time, float frame_rate) -> int64_t;
[[nodiscard]] auto get_frame_time(int64_t frame, float frame_rate) -> float;

class Frame_range
{
public:
    int64_t first;
    int64_t last;
};

[[nodiscard]] auto get_frame_range(float start_time, float end_time, float frame_rate) -> Frame_range;

// The time is the time of a frame, to the precision of a float.
[[nodiscard]] auto is_on_frame(float time, float frame_rate) -> bool;
[[nodiscard]] auto snap_to_frame(float time, float frame_rate) -> float;

// "f 12", or "f ~12" when the time is not on a frame; the text is cut to fit the buffer.
void format_frame(std::span<char> buffer, float time, float frame_rate);

} // namespace editor
