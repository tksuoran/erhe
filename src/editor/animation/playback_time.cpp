#include "animation/playback_time.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

// About 31 years: sums and differences of a few such times fit an int64_t.
constexpr double c_max_playback_ns = 1.0e18;

[[nodiscard]] auto round_to_playback_ns(const double time_ns) -> int64_t
{
    return static_cast<int64_t>(std::llround(std::clamp(time_ns, -c_max_playback_ns, c_max_playback_ns)));
}

} // anonymous namespace

auto to_playback_ns(const float seconds) -> int64_t
{
    return round_to_playback_ns(static_cast<double>(seconds) * 1.0e9);
}

auto to_playback_seconds(const int64_t time_ns) -> float
{
    return static_cast<float>(static_cast<double>(time_ns) / 1.0e9);
}

auto make_playback_time(const float seconds) -> Playback_time
{
    return Playback_time{.ns = to_playback_ns(seconds), .seconds = seconds};
}

auto make_playback_time(const int64_t time_ns, const Playback_time& start, const Playback_time& end) -> Playback_time
{
    if (time_ns >= end.ns) {
        return end;
    }
    return (time_ns <= start.ns) ? start : Playback_time{.ns = time_ns, .seconds = to_playback_seconds(time_ns)};
}

auto get_playback_step_ns(const int64_t advance_ns, const float speed) -> int64_t
{
    return round_to_playback_ns(static_cast<double>(advance_ns) * static_cast<double>(speed));
}

auto wrap_playback_time(const int64_t time_ns, const int64_t start_ns, const int64_t end_ns) -> int64_t
{
    const int64_t length = end_ns - start_ns;
    if (time_ns > end_ns) {
        const int64_t overshoot = (time_ns - end_ns) % length;
        return (overshoot == 0) ? end_ns : (start_ns + overshoot);
    }
    if (time_ns < start_ns) {
        const int64_t overshoot = (start_ns - time_ns) % length;
        return (overshoot == 0) ? start_ns : (end_ns - overshoot);
    }
    return time_ns;
}

} // namespace editor
