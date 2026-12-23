#pragma once

#include "sample_player.hpp"
#include "sound_output.hpp"

#include <memory>
#include <vector>

namespace bfxr {

enum class Sound_device : unsigned int {
    standard = 0, // the one the system has for sound
    none,         // nothing is opened
    silent,       // for a test: the sounds are read in real time and go nowhere
    missing       // for a test: a computer without one
};

enum class Device_state : unsigned int {
    closed = 0, // there was nothing to hear yet
    open,
    failed
};

// Plays with miniaudio. The device is opened at the first sound. Main thread.
class Audio_output final : public ISound_output
{
public:
    explicit Audio_output(Sound_device device);
    ~Audio_output() noexcept override;

    Audio_output  (const Audio_output&) = delete;
    Audio_output  (Audio_output&&)      = delete;
    void operator=(const Audio_output&) = delete;
    void operator=(Audio_output&&)      = delete;

    // Implements ISound_output. Nothing plays without a device.
    void play(const std::shared_ptr<const std::vector<float>>& samples, Playback playback) override;
    void stop() override;

    [[nodiscard]] auto get_device_state  () const -> Device_state;
    [[nodiscard]] auto get_playback_state() const -> Playback_state;
    [[nodiscard]] auto get_play_count    () const -> int; // calls of play(), also without a device

private:
    class Device;

    void open_device();

    Sound_device            m_sound_device;
    Device_state            m_device_state{Device_state::closed};
    Sample_player           m_player;
    int                     m_play_count{0};
    std::unique_ptr<Device> m_device; // its thread reads m_player
};

} // namespace bfxr
