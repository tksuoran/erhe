#pragma once

#include "sound_output.hpp"

#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace bfxr {

class Playback_state
{
public:
    bool        is_playing{false};
    std::size_t frame     {0}; // the next sample to read; 0 when nothing plays
};

// The one sound that plays, between the main thread and the device thread
class Sample_player
{
public:
    // Main thread. These release the samples that played before, which read() never does.
    void play(std::shared_ptr<const std::vector<float>> samples, Playback playback);
    void stop();

    [[nodiscard]] auto get_state() const -> Playback_state;

    // Device thread. Silence follows the end of the sound.
    void read(std::span<float> out_samples);

private:
    mutable std::mutex                        m_mutex;
    std::shared_ptr<const std::vector<float>> m_samples; // kept after the end of the sound
    Playback                                  m_playback{Playback::once};
    Playback_state                            m_state;
};

} // namespace bfxr
