#pragma once

#include "map_sounds.hpp"

#include <cstddef>
#include <memory>
#include <optional>

namespace power_deluxe {

enum class Sound_device : unsigned int {
    standard = 0, // the one the system has for sound
    none,         // nothing is opened
    silent,       // for a test: the sounds are mixed and go nowhere
    missing       // for a test: a computer without one
};

enum class Sound_state : unsigned int {
    closed = 0, // there was nothing to hear yet
    open,
    failed
};

[[nodiscard]] auto c_str(Sound_state state) -> const char*;

// Plays what Map_sounds decides, with miniaudio. The device is opened at the first sound.
class Sound_player final : public ISound_output
{
public:
    explicit Sound_player(Sound_device device);
    ~Sound_player() noexcept override;

    // Implements ISound_output; main thread
    void start_loop     (const Sound& sound) override;
    void stop_loop      () override;
    void start_explosion(std::size_t slot, const Sound& sound) override;
    void set_volume     (float volume) override;

    // While the program is in the background: the device stands still, no explosion is kept, and resume() starts the loop again
    void suspend();
    void resume ();

    [[nodiscard]] auto get_state() const -> Sound_state;

private:
    class Engine;

    [[nodiscard]] auto get_engine() -> Engine*; // nullptr without a device
    void allow_retry();

    Sound_device            m_device;
    Sound_state             m_state {Sound_state::closed};
    float                   m_volume{1.0f};
    bool                    m_is_suspended{false};
    std::optional<Sound>    m_loop; // that was asked for
    std::unique_ptr<Engine> m_engine;
};

} // namespace power_deluxe
