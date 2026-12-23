#include "erhe_bfxr/synths/signlr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

// js/synths/Signlr.js

Signlr::Signlr()
    : Preset_synth{"Signlr"}
{
}

auto Signlr::param_is_disabled(const std::string_view name) const -> bool
{
    return (get_number("encoding") == 4.0) && ((name == "symbols") || (name == "corruption") || (name == "interference"));
}

void Signlr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    Preset_synth::set_param(name, value, locks);
    if ((name == "packets") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("packets", js::round(get_number("packets")));
    }
}

// js/audio/Signlr_DSP.js: packet scheduling with frequency/phase coding, dropouts and radio echoes
auto Signlr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       tau      = 2.0 * js::pi;
    const double       duration = Sound_dsp::value(p, "duration", 1.4, 0.15, 5.0);
    std::vector<float> output   = Sound_dsp::make_buffer(js::round(duration * rate));
    const double       length   = static_cast<double>(output.size());
    const double       volume   = Sound_dsp::value(p, "masterVolume", 0.5);
    if (volume == 0.0) {
        return Sound_dsp::finish(std::move(output), 0.0);
    }
    const double seed     = Sound_dsp::value(p, "seed", 0.5);
    Random       random   = Sound_dsp::rng(seed);
    const double encoding = js::round(Sound_dsp::value(p, "encoding", 0.0, 0.0, 4.0));
    if (encoding == 4.0) {
        return pings();
    }
    const double carrier        = 90.0 * js::pow(2.0, Sound_dsp::value(p, "carrier", 0.55) * 5.7);
    const double deviation      = Sound_dsp::value(p, "deviation", 0.35);
    const double drift          = Sound_dsp::value(p, "drift", 0.0, -1.0, 1.0);
    const double interference   = Sound_dsp::value(p, "interference", 0.08);
    const double corruption     = Sound_dsp::value(p, "corruption", 0.08);
    const double echo           = Sound_dsp::value(p, "echo", 0.15);
    const double symbols        = 4.0 + (176.0 * js::pow(Sound_dsp::value(p, "symbols", 0.4), 2.0));
    const double symbol_samples = rate / symbols;
    const double packets        = js::round(Sound_dsp::value(p, "packets", 3.0, 1.0, 12.0));
    const double slot           = length / packets;
    const double active         = slot * (1.0 - Sound_dsp::value(p, "gap", 0.25, 0.0, 0.85));
    const double edge           = js::min(rate * 0.005, active * 0.12);
    const double symbol_edge    = js::min(rate * 0.0007, symbol_samples * 0.06);
    const double delay_a        = js::round(rate * (0.073 + (seed * 0.041)));
    const double delay_b        = js::round(delay_a * 1.79);

    double       phase           = random() * tau;
    double       last_symbol     = -1.0;
    double       last_packet     = -1.0;
    double       bit             = 1.0;
    double       symbol_gain     = 1.0;
    double       noise_low       = 0.0;
    double       radio_low       = 0.0;
    double       phase_code      = 0.0;
    double       scramble        = 0.0;
    double       carrier_now     = carrier * js::pow(2.0, -drift * 0.5);
    const double drift_step      = js::pow(2.0, drift / length);
    const double heterodyne_step = (tau * ((carrier * 1.013) + 37.0)) / rate;
    double       heterodyne      = random() * tau;
    for (std::size_t i = 0; i < output.size(); ++i) {
        const double position        = static_cast<double>(i);
        const double packet          = js::min(packets - 1.0, js::floor(position / slot));
        const double local           = position - (packet * slot);
        const double symbol          = js::floor(local / symbol_samples);
        const double symbol_position = local - (symbol * symbol_samples);
        const double unit            = symbol_position / symbol_samples;
        if ((packet != last_packet) || (symbol != last_symbol)) {
            last_packet = packet;
            last_symbol = symbol;
            // A four-symbol sync word precedes the seeded payload in every packet
            bit = (symbol < 4.0)
                ? ((js::mod(symbol + packet, 2.0) != 0.0) ? 1.0 : -1.0)
                : ((random() < 0.5) ? -1.0 : 1.0);
            symbol_gain = (random() < (corruption * 0.85)) ? 0.025 : 1.0;
            phase_code  = (bit > 0.0) ? 0.0 : js::pi;
            scramble    = corruption * ((random() * 2.0) - 1.0);
        }
        double frequency = carrier_now;
        if (encoding == 0.0) {
            frequency *= js::pow(2.0, ((deviation * bit) * 0.7) + (scramble * 0.2));
        }
        if (encoding == 2.0) {
            frequency *= js::pow(2.0, (deviation * (1.0 - (unit * 2.0))) + (scramble * 0.2));
        }
        if (encoding == 3.0) {
            frequency *= 1.0 + ((deviation * 0.3) * bit);
        }
        phase       += (tau * js::min(14000.0, js::max(30.0, frequency))) / rate;
        carrier_now *= drift_step;
        heterodyne  += heterodyne_step;
        const double noise = (random() * 2.0) - 1.0;
        noise_low += (noise - noise_low) * 0.08;
        double encoded = 0.0;
        if (encoding == 1.0) {
            encoded = js::sin(phase + (phase_code * (0.25 + (deviation * 0.75))));
        } else if (encoding == 2.0) {
            encoded = js::sin(phase) * js::exp(-unit * (5.0 + (deviation * 5.0)));
        } else if (encoding == 3.0) {
            encoded = js::sin(phase) * (0.62 + (0.38 * js::sin((phase * 0.037) + bit)));
        } else {
            encoded = js::sin(phase) + ((0.08 * deviation) * js::sin(phase * 2.0));
        }
        const double packet_envelope = js::max(0.0, js::min(1.0, local / edge, (active - local) / edge));
        const double bit_envelope    = (encoding == 2.0)
            ? js::min(1.0, symbol_position / symbol_edge)
            : (0.88 + (0.12 * js::min(1.0, symbol_position / symbol_edge, (symbol_samples - symbol_position) / symbol_edge)));
        const double radio           = ((noise - noise_low) * 0.22) + (js::sin(heterodyne) * 0.14);
        const double squelch         = 0.4 + (0.6 * packet_envelope);
        double sample = ((((encoded * 0.52) * symbol_gain) * packet_envelope) * bit_envelope) + ((radio * interference) * squelch);
        // A narrow receiver rolls off the roughest static in radio mode
        radio_low += (sample - radio_low) * 0.3;
        if (encoding == 3.0) {
            sample = radio_low;
        }
        if (position >= delay_a) {
            sample += (static_cast<double>(output[static_cast<std::size_t>(position - delay_a)]) * echo) * 0.38;
        }
        if (position >= delay_b) {
            sample -= (static_cast<double>(output[static_cast<std::size_t>(position - delay_b)]) * echo) * 0.17;
        }
        output[i] = js::fround(sample);
    }
    return Sound_dsp::finish(std::move(output), volume);
}

auto Signlr::pings() const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       rate     = Sound_dsp::rate;
    const double       tau      = js::pi * 2.0;
    const double       duration = Sound_dsp::value(p, "duration", 1.4, 0.15, 5.0);
    const double       packets  = js::round(Sound_dsp::value(p, "packets", 2.0, 1.0, 12.0));
    std::vector<float> out      = Sound_dsp::make_buffer(js::round(duration * rate));
    const double       length   = static_cast<double>(out.size());
    Random             rng      = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const double       root     = 170.0 * js::pow(2.0, Sound_dsp::value(p, "carrier", 0.55) * 4.1);
    const double       color    = Sound_dsp::value(p, "deviation", 0.15);
    const double       fall     = Sound_dsp::value(p, "gap", 0.5, 0.0, 0.85);
    const double       echo     = Sound_dsp::value(p, "echo", 0.4);
    const double       drift    = Sound_dsp::value(p, "drift", 0.0, -1.0, 1.0);

    // Each seed describes one struck resonator, shared by the whole scan
    std::array<double, 4> ratios{1.0, 0.0, 0.0, 0.0};
    ratios[1] = 2.01 + (rng() * 0.12);
    ratios[2] = 3.1 + (rng() * 1.7);
    ratios[3] = 5.2 + (rng() * 2.2);
    const std::array<double, 4> weights{0.8, 0.06 + (color * 0.28), 0.03 + (color * 0.17), 0.02 + (color * 0.1)};
    const double                ring = 0.045 + ((1.0 - fall) * 0.6);
    const double                step = duration / packets;
    std::array<double, 4>       phases{};
    for (double& phase : phases) {
        phase = rng() * tau;
    }
    const int packet_count = static_cast<int>(packets);
    for (int packet_index = 0; packet_index < packet_count; ++packet_index) {
        const double packet    = static_cast<double>(packet_index);
        const double start     = js::round((packet * step) * rate);
        const double frequency = root * js::pow(2.0, (drift * packet) / js::max(1.0, packets - 1.0));
        const double end       = js::min(rate * (ring * 6.0), length - start);
        for (int ping_index = 0; static_cast<double>(ping_index) < end; ++ping_index) {
            const double i      = static_cast<double>(ping_index);
            const double t      = i / rate;
            const double attack = 1.0 - js::exp(-t / 0.0007);
            double       sample = 0.0;
            for (std::size_t h = 0; h < ratios.size(); ++h) {
                if ((frequency * ratios[h]) > 18000.0) {
                    continue;
                }
                const double phase = ((tau * frequency) * ratios[h]) * (t + ((color * 0.0008) * (1.0 - js::exp(-t / 0.006))));
                sample += (js::sin(phase + phases[h]) * weights[h]) * js::exp((-t * (1.0 + (static_cast<double>(h) * 1.4))) / ring);
            }
            sample *= attack * 0.7;
            const std::size_t at = static_cast<std::size_t>(start + i);
            out[at] = js::fround(static_cast<double>(out[at]) + sample);
            for (int repeat_index = 1; repeat_index <= 3; ++repeat_index) {
                const double repeat = static_cast<double>(repeat_index);
                const double target = (start + i) + js::round((rate * (0.062 + (Sound_dsp::value(p, "seed", 0.5) * 0.055))) * repeat);
                if (target < length) {
                    const std::size_t echo_at = static_cast<std::size_t>(target);
                    out[echo_at] = js::fround(static_cast<double>(out[echo_at]) + (sample * js::pow(echo * 0.52, repeat)));
                }
            }
        }
    }
    return Sound_dsp::finish(std::move(out), Sound_dsp::value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
