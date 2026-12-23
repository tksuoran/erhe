#include "recording_output.hpp"

namespace bfxr::test {

void Recording_output::play(const std::shared_ptr<const std::vector<float>>& samples, const Playback in_playback)
{
    ++play_count;
    playing  = samples;
    playback = in_playback;
}

void Recording_output::stop()
{
    ++stop_count;
    playing.reset();
}

void Recording_output::reset()
{
    play_count = 0;
    stop_count = 0;
    playing.reset();
}

} // namespace bfxr::test
