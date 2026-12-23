#pragma once

#include <memory>
#include <vector>

namespace bfxr {

enum class Playback { once, loop };

// What the model needs from the audio device. Called on the main thread, during the edit.
class ISound_output
{
public:
    virtual ~ISound_output() noexcept = default;

    // Mono samples at erhe::bfxr::sample_rate, never nullptr; replaces the sound that plays
    virtual void play(const std::shared_ptr<const std::vector<float>>& samples, Playback playback) = 0;
    // Can come when nothing plays
    virtual void stop() = 0;
};

} // namespace bfxr
