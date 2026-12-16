#include "animation/frame_time.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace editor {

auto get_nearest_frame(const float time, const float frame_rate) -> int64_t
{
    return static_cast<int64_t>(std::llround(static_cast<double>(time) * static_cast<double>(frame_rate)));
}

auto get_frame_time(const int64_t frame, const float frame_rate) -> float
{
    return static_cast<float>(static_cast<double>(frame) / static_cast<double>(frame_rate));
}

auto get_frame_range(const float start_time, const float end_time, const float frame_rate) -> Frame_range
{
    // Compare in the same float seconds that seeking to a frame stores.
    int64_t first = get_nearest_frame(start_time, frame_rate);
    int64_t last  = get_nearest_frame(end_time, frame_rate);
    if (get_frame_time(first, frame_rate) < start_time) {
        ++first;
    }
    if (get_frame_time(last, frame_rate) > end_time) {
        --last;
    }
    return Frame_range{first, std::max(first, last)};
}

auto is_on_frame(const float time, const float frame_rate) -> bool
{
    const float frame_time = get_frame_time(get_nearest_frame(time, frame_rate), frame_rate);
    return std::abs(time - frame_time) <= (4.0f * std::numeric_limits<float>::epsilon() * std::max(1.0f, std::abs(time)));
}

auto snap_to_frame(const float time, const float frame_rate) -> float
{
    return get_frame_time(get_nearest_frame(time, frame_rate), frame_rate);
}

void format_frame(const std::span<char> buffer, const float time, const float frame_rate)
{
    if (buffer.empty()) {
        return;
    }
    snprintf(buffer.data(), buffer.size(), "f %s%lld", is_on_frame(time, frame_rate) ? "" : "~", static_cast<long long>(get_nearest_frame(time, frame_rate)));
}

} // namespace editor
