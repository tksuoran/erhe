#include "game/sound_player.hpp"

#include "power_deluxe_log.hpp"
#include "sample_reader.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"

#include "miniaudio.h"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace power_deluxe {

namespace {

constexpr float       voice_volume = 0.5f; // two sounds at their loudest fit
constexpr ma_uint32   fade_ms      = 5;    // no click at a start and a stop that the sample does not have
constexpr ma_uint32   stop_ms      = 100;  // after the fade: a stop takes effect for a whole block of samples
constexpr std::size_t voice_count  = 12;   // the loop, the explosions and those that fade out

// A data source of miniaudio at the sample rate of the mixer
class Sample_source
{
public:
    ma_data_source_base base; // miniaudio gives a pointer to it
    Sample_reader       reader;
};
static_assert(std::is_standard_layout_v<Sample_source>);

auto read_source(ma_data_source* const source, void* const out_frames, const ma_uint64 frame_count, ma_uint64* const out_read_count) -> ma_result
{
    Sample_reader& reader = reinterpret_cast<Sample_source*>(source)->reader;
    *out_read_count = reader.read(std::span<float>{static_cast<float*>(out_frames), static_cast<std::size_t>(frame_count)});
    return (*out_read_count < frame_count) ? MA_AT_END : MA_SUCCESS;
}

auto get_source_format(ma_data_source*, ma_format* const out_format, ma_uint32* const out_channels, ma_uint32* const out_sample_rate, ma_channel* const out_map, const size_t map_size)
    -> ma_result
{
    *out_format      = ma_format_f32;
    *out_channels    = 1;
    *out_sample_rate = 0; // that of the mixer
    ma_channel_map_init_standard(ma_standard_channel_map_default, out_map, map_size, 1);
    return MA_SUCCESS;
}

constexpr ma_data_source_vtable source_functions{.onRead = read_source, .onGetDataFormat = get_source_format};

}

auto c_str(const Sound_state state) -> const char*
{
    switch (state) {
        case Sound_state::closed: return "closed";
        case Sound_state::open:   return "open";
        default:                  return "failed";
    }
}

// The mutex guards what the mixer plays. The device thread waits for it, so nothing is made, freed or logged under it.
class Sound_player::Engine
{
public:
    Engine() = default;
    Engine(const Engine&) = delete;
    auto operator=(const Engine&) -> Engine& = delete;

    ~Engine() noexcept
    {
        if (m_has_device) {
            ma_device_uninit(&m_device); // ends the device thread
        }
        for (Voice& voice : m_voices) {
            free_voice(voice);
        }
        if (m_has_mixer) {
            ma_engine_uninit(&m_mixer);
        }
        if (m_has_context) {
            ma_context_uninit(&m_context);
        }
    }

    [[nodiscard]] auto open(const Sound_device device) -> bool
    {
        if (!open_device(device)) {
            return false;
        }
        ma_engine_config config = ma_engine_config_init();
        config.noDevice   = MA_TRUE; // on_data() reads it
        config.channels   = m_device.playback.channels;
        config.sampleRate = m_device.sampleRate;
        m_result    = ma_engine_init(&config, &m_mixer);
        m_has_mixer = m_result == MA_SUCCESS;
        if (!m_has_mixer) {
            return false;
        }
        for (std::size_t i = 0; i < sound_effects.size(); ++i) {
            load(sound_effects[i], m_samples[i]);
        }
        m_result = ma_device_start(&m_device);
        return m_result == MA_SUCCESS;
    }

    [[nodiscard]] auto describe() const -> std::string
    {
        return fmt::format("{}, {}, {} Hz", ma_get_backend_name(m_context.backend), m_device.playback.name, m_device.sampleRate);
    }

    [[nodiscard]] auto get_error() const -> const char*
    {
        return ma_result_description(m_result);
    }

    // The mixer stands still with the device, so what fades out here is silent after the first moment of resume()
    void suspend()
    {
        fade_out(m_loop);
        for (Voice*& voice : m_explosions) {
            fade_out(voice);
        }
        ma_device_stop(&m_device);
    }

    [[nodiscard]] auto resume() -> bool
    {
        m_result = ma_device_start(&m_device);
        return m_result == MA_SUCCESS;
    }

    void set_volume(const float volume)
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        ma_engine_set_volume(&m_mixer, volume);
    }

    void start_loop(const Sound& sound)
    {
        fade_out(m_loop);
        m_loop = start(sound, Sample_end::loop);
    }

    void stop_loop()
    {
        fade_out(m_loop);
    }

    void start_explosion(const std::size_t slot, const Sound& sound)
    {
        fade_out(m_explosions[slot]);
        m_explosions[slot] = start(sound, Sample_end::stop);
    }

private:
    class Voice
    {
    public:
        Sample_source source;
        ma_sound      sound;
        bool          is_made{false};
    };

    static void on_data(ma_device* const device, void* const out_frames, const void*, const ma_uint32 frame_count)
    {
        Engine* const engine = static_cast<Engine*>(device->pUserData);
        const std::lock_guard<std::mutex> lock{engine->m_mutex};
        ma_engine_read_pcm_frames(&engine->m_mixer, out_frames, frame_count, nullptr);
    }

    // The first backend with a device; the null backend of miniaudio would always be one
    [[nodiscard]] auto open_device(const Sound_device device) -> bool
    {
        if (device == Sound_device::silent) {
            return open_device(ma_backend_null);
        }
        if (device == Sound_device::missing) {
            return open_device(ma_backend_custom); // has no functions
        }
        for (int backend = 0; backend < static_cast<int>(ma_backend_custom); ++backend) {
            if (open_device(static_cast<ma_backend>(backend))) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] auto open_device(const ma_backend backend) -> bool
    {
        ma_result result = ma_context_init(&backend, 1, nullptr, &m_context);
        if (result != MA_SUCCESS) {
            m_result = (m_result == MA_SUCCESS) ? result : m_result;
            return false;
        }
        ma_device_config config = ma_device_config_init(ma_device_type_playback);
        config.playback.format   = ma_format_f32;
        config.playback.channels = 2;
        config.dataCallback      = &Engine::on_data;
        config.pUserData         = this;
#if defined(__ANDROID__)
        // The low latency stream of AAudio does not always start: doc/power_deluxe.md "Sound"
        config.performanceProfile       = ma_performance_profile_conservative;
        config.periodSizeInMilliseconds = 40;
        config.aaudio.allowSetBufferCapacity = true; // else miniaudio ignores the period size
#endif
        result = ma_device_init(&m_context, &config, &m_device);
        if (result != MA_SUCCESS) {
            ma_context_uninit(&m_context);
            m_result = result; // says more than a backend that this system does not have
            return false;
        }
        m_has_context = true;
        m_has_device  = true;
        return true;
    }

    static void load(const Sound_effect& effect, std::vector<float>& out_samples)
    {
        const std::filesystem::path      path = erhe::file::get_resource_path(fmt::format("res/power_deluxe/sounds/{}.wav", effect.name));
        const std::optional<std::string> file = erhe::file::read("sound", path);
        if (!file.has_value()) {
            log_sound->error("Cannot read {}", erhe::file::to_string(path));
            return;
        }
        ma_decoder_config config      = ma_decoder_config_init(ma_format_f32, 1, 0); // its sample rate is not used
        ma_uint64         frame_count = 0;
        void*             frames      = nullptr;
        const ma_result   result      = ma_decode_memory(file->data(), file->size(), &config, &frame_count, &frames);
        if (result != MA_SUCCESS) {
            log_sound->error("Cannot read {}: {}", erhe::file::to_string(path), ma_result_description(result));
            return;
        }
        const float* const samples = static_cast<const float*>(frames);
        out_samples.assign(samples, samples + frame_count);
        ma_free(frames, nullptr);
    }

    [[nodiscard]] auto get_frames(const ma_uint32 milliseconds) const -> ma_uint64
    {
        return (static_cast<ma_uint64>(milliseconds) * ma_engine_get_sample_rate(&m_mixer)) / 1000;
    }

    static void free_voice(Voice& voice)
    {
        if (voice.is_made) {
            ma_sound_uninit(&voice.sound);
            ma_data_source_uninit(&voice.source.base);
            voice.is_made = false;
        }
    }

    void fade_out(Voice*& voice)
    {
        if (voice != nullptr) {
            const std::lock_guard<std::mutex> lock{m_mutex};
            ma_sound_set_fade_in_pcm_frames    (&voice->sound, -1.0f, 0.0f, get_frames(fade_ms)); // from its volume now
            ma_sound_set_stop_time_in_pcm_frames(&voice->sound, ma_engine_get_time(&m_mixer) + get_frames(stop_ms));
            voice = nullptr;
        }
    }

    // One that has ended, or one that fades out when all are in use
    [[nodiscard]] auto take_voice() -> Voice&
    {
        const auto is_held = [this](const Voice& voice) -> bool {
            return (&voice == m_loop) || (std::find(m_explosions.begin(), m_explosions.end(), &voice) != m_explosions.end());
        };
        Voice* taken = nullptr;
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            for (Voice& voice : m_voices) {
                if (!voice.is_made || (ma_sound_is_playing(&voice.sound) == MA_FALSE)) {
                    taken = &voice;
                    break;
                }
                if (!is_held(voice)) {
                    taken = &voice;
                }
            }
            if (taken->is_made) {
                ma_node_detach_output_bus(&taken->sound, 0); // the device thread can not reach it from now on
            }
        }
        std::replace(m_explosions.begin(), m_explosions.end(), taken, static_cast<Voice*>(nullptr));
        free_voice(*taken);
        return *taken;
    }

    // Returns nullptr when there is nothing to play
    [[nodiscard]] auto start(const Sound& sound, const Sample_end end) -> Voice*
    {
        const std::vector<float>& samples = m_samples[sound.effect];
        if (samples.empty()) {
            return nullptr;
        }
        Voice&       voice = take_voice();
        const double step  = sound.sample_rate / static_cast<double>(ma_engine_get_sample_rate(&m_mixer));
        voice.source.reader = Sample_reader{samples, sound_effects[sound.effect].loop_begin, end, step};
        ma_data_source_config config = ma_data_source_config_init();
        config.vtable = &source_functions;
        ma_data_source_init(&config, &voice.source.base);
        const ma_result result = ma_sound_init_from_data_source(
            &m_mixer, &voice.source.base, MA_SOUND_FLAG_NO_SPATIALIZATION | MA_SOUND_FLAG_NO_PITCH | MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT, nullptr, &voice.sound
        );
        if (result != MA_SUCCESS) {
            ma_data_source_uninit(&voice.source.base);
            log_sound->warn("A sound cannot be played: {}", ma_result_description(result));
            return nullptr;
        }
        voice.is_made = true;
        ma_sound_set_volume            (&voice.sound, voice_volume);
        ma_sound_set_fade_in_pcm_frames(&voice.sound, 0.0f, 1.0f, get_frames(fade_ms));
        const std::lock_guard<std::mutex> lock{m_mutex};
        ma_node_attach_output_bus(&voice.sound, 0, ma_engine_get_endpoint(&m_mixer), 0); // has the same channels: can not fail
        ma_sound_start           (&voice.sound);
        return &voice;
    }

    std::mutex         m_mutex;
    ma_context         m_context;
    ma_device          m_device;
    ma_engine          m_mixer;
    ma_result          m_result     {MA_SUCCESS};
    bool               m_has_context{false};
    bool               m_has_device {false};
    bool               m_has_mixer  {false};
    std::array<std::vector<float>, sound_effects.size()>    m_samples; // the voices read them
    std::array<Voice, voice_count>                          m_voices;
    Voice*                                                  m_loop      {nullptr};
    std::array<Voice*, Map_sounds::explosion_slot_count>    m_explosions{};
};

Sound_player::Sound_player(const Sound_device device)
    : m_device{device}
{
}

Sound_player::~Sound_player() noexcept = default;

auto Sound_player::get_engine() -> Engine*
{
    if ((m_state == Sound_state::closed) && (m_device != Sound_device::none)) {
        std::unique_ptr<Engine> engine = std::make_unique<Engine>();
        if (engine->open(m_device)) {
            m_state  = Sound_state::open;
            m_engine = std::move(engine);
            m_engine->set_volume(m_volume);
            log_sound->info("Sound is played with {}", m_engine->describe());
        } else {
            m_state = Sound_state::failed; // tried again by allow_retry()
            log_sound->info("There is no sound, no device can be opened: {}", engine->get_error());
        }
    }
    return m_engine.get();
}

void Sound_player::allow_retry()
{
    if (m_state == Sound_state::failed) {
        m_state = Sound_state::closed; // the next sound opens the device
    }
}

void Sound_player::suspend()
{
    m_is_suspended = true;
    if (m_engine) {
        m_engine->suspend();
    }
}

void Sound_player::resume()
{
    m_is_suspended = false;
    allow_retry();
    if (m_engine && !m_engine->resume()) {
        log_sound->info("The sound device is opened again: {}", m_engine->get_error());
        m_engine.reset();
        m_state = Sound_state::closed; // the next sound opens it
    }
    if (m_loop.has_value()) {
        start_loop(Sound{m_loop.value()});
    }
}

void Sound_player::start_loop(const Sound& sound)
{
    m_loop = sound;
    if (m_is_suspended) {
        return;
    }
    if (Engine* const engine = get_engine(); engine != nullptr) {
        engine->start_loop(sound);
    }
}

void Sound_player::stop_loop()
{
    m_loop.reset();
    if (m_engine) {
        m_engine->stop_loop();
    }
}

void Sound_player::start_explosion(const std::size_t slot, const Sound& sound)
{
    if (m_is_suspended) {
        return;
    }
    if (Engine* const engine = get_engine(); engine != nullptr) {
        engine->start_explosion(slot, sound);
    }
}

void Sound_player::set_volume(const float volume)
{
    if ((m_volume <= 0.0f) && (volume > 0.0f)) {
        allow_retry(); // the player has switched the sound on
    }
    m_volume = volume;
    if (m_engine) {
        m_engine->set_volume(volume);
    }
}

auto Sound_player::get_state() const -> Sound_state
{
    return m_state;
}

} // namespace power_deluxe
