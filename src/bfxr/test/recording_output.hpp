#pragma once

#include "sound_output.hpp"

#include <vector>

namespace bfxr::test {

class Recording_output final : public ISound_output
{
public:
    // Implements ISound_output
    void play(const std::shared_ptr<const std::vector<float>>& samples, Playback playback) override;
    void stop() override;

    void reset();

    int                                       play_count{0};
    int                                       stop_count{0};
    Playback                                  playback  {Playback::once};
    std::shared_ptr<const std::vector<float>> playing; // nullptr after a stop
};

} // namespace bfxr::test
