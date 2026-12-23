#include "audio_output.hpp"
#include "bfxr_log.hpp"

#include "erhe_bfxr/decoder.hpp"

#include "miniaudio.h"

#include <spdlog/spdlog.h>

#include <span>
#include <string>
#include <utility>

namespace bfxr {

class Audio_output::Device
{
public:
    explicit Device(Sample_player& player)
        : m_player{player}
    {
    }

    ~Device() noexcept
    {
        if (m_is_made) {
            ma_device_uninit(&m_device); // ends the device thread
            ma_context_uninit(&m_context);
        }
    }

    Device        (const Device&) = delete;
    Device        (Device&&)      = delete;
    void operator=(const Device&) = delete;
    void operator=(Device&&)      = delete;

    [[nodiscard]] auto open(const Sound_device sound_device) -> bool
    {
        if (!make(sound_device)) {
            return false;
        }
        m_result = ma_device_start(&m_device);
        return m_result == MA_SUCCESS;
    }

    [[nodiscard]] auto describe() const -> std::string
    {
        return fmt::format("{}, {}, {} Hz", ma_get_backend_name(m_context.backend), m_device.playback.name, m_device.playback.internalSampleRate);
    }

    [[nodiscard]] auto get_error() const -> const char*
    {
        return ma_result_description(m_result);
    }

private:
    static void on_data(ma_device* const device, void* const out_frames, const void*, const ma_uint32 frame_count)
    {
        static_cast<Device*>(device->pUserData)->m_player.read(std::span<float>{static_cast<float*>(out_frames), frame_count});
    }

    // The first backend with a device; the null backend of miniaudio would always be one
    [[nodiscard]] auto make(const Sound_device sound_device) -> bool
    {
        if (sound_device == Sound_device::silent) {
            return make(ma_backend_null);
        }
        if (sound_device == Sound_device::missing) {
            return make(ma_backend_custom); // has no functions
        }
        for (int backend = 0; backend < static_cast<int>(ma_backend_custom); ++backend) {
            if (make(static_cast<ma_backend>(backend))) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] auto make(const ma_backend backend) -> bool
    {
        ma_result result = ma_context_init(&backend, 1, nullptr, &m_context);
        if (result != MA_SUCCESS) {
            m_result = (m_result == MA_SUCCESS) ? result : m_result;
            return false;
        }
        // miniaudio converts to the channels and the rate of the device
        ma_device_config config = ma_device_config_init(ma_device_type_playback);
        config.playback.format   = ma_format_f32;
        config.playback.channels = 1;
        config.sampleRate        = static_cast<ma_uint32>(erhe::bfxr::sample_rate);
        config.dataCallback      = &Device::on_data;
        config.pUserData         = this;
        result = ma_device_init(&m_context, &config, &m_device);
        if (result != MA_SUCCESS) {
            ma_context_uninit(&m_context);
            m_result = result; // says more than a backend that this system does not have
            return false;
        }
        m_is_made = true;
        return true;
    }

    Sample_player& m_player;
    ma_context     m_context;
    ma_device      m_device;
    ma_result      m_result {MA_SUCCESS};
    bool           m_is_made{false};
};

Audio_output::Audio_output(const Sound_device device)
    : m_sound_device{device}
{
}

Audio_output::~Audio_output() noexcept = default;

void Audio_output::open_device()
{
    std::unique_ptr<Device> device = std::make_unique<Device>(m_player);
    if (device->open(m_sound_device)) {
        m_device_state = Device_state::open;
        m_device       = std::move(device);
        log_audio->info("Sound is played with {}", m_device->describe());
    } else {
        m_device_state = Device_state::failed; // not tried again
        log_audio->warn("There is no sound, no device can be opened: {}", device->get_error());
    }
}

void Audio_output::play(const std::shared_ptr<const std::vector<float>>& samples, const Playback playback)
{
    ++m_play_count;
    if ((m_device_state == Device_state::closed) && (m_sound_device != Sound_device::none)) {
        open_device();
    }
    if (m_device_state == Device_state::open) {
        m_player.play(samples, playback);
    }
}

void Audio_output::stop()
{
    m_player.stop();
}

auto Audio_output::get_device_state() const -> Device_state
{
    return m_device_state;
}

auto Audio_output::get_playback_state() const -> Playback_state
{
    return m_player.get_state();
}

auto Audio_output::get_play_count() const -> int
{
    return m_play_count;
}

} // namespace bfxr
