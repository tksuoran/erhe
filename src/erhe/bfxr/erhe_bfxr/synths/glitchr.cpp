#include "erhe_bfxr/synths/glitchr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

class Grain
{
public:
    double age;
    double length;
    double head;
    double speed;
};

class Partial
{
public:
    double phase;
    double frequency;
    double gain;
};

} // anonymous namespace

// js/synths/Glitchr.js

Glitchr::Glitchr()
    : Preset_synth{"Glitchr"}
{
}

void Glitchr::apply_params(const Params& params, const Locks locks)
{
    constexpr std::array<std::string_view, 10> old_keys{
        "masterVolume", "seed", "duration", "pitch", "fragment", "repeat", "chaos", "dropout", "crush", "rate"
    };
    bool is_old = !params.contains("mode");
    for (const std::string_view key : old_keys) {
        is_old = is_old && params.contains(key);
    }
    if (is_old) {
        set_param("mode", param_default("mode"), locks);
    }
    Preset_synth::apply_params(params, locks);
}

// js/audio/Glitchr_DSP.js: captured plucks and transients are damaged by independent read/coding failures
auto Glitchr::render(Random&) const -> std::vector<float>
{
    const Params&      p         = get_params();
    const double       rate      = Sound_dsp::rate;
    const double       tau       = js::pi * 2.0;
    const double       duration  = Sound_dsp::value(p, "duration", 0.7, 0.08, 4.0);
    std::vector<float> out       = Sound_dsp::make_buffer(js::round(duration * rate));
    const double       length    = static_cast<double>(out.size());
    Random             random    = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const double       mode      = js::round(Sound_dsp::value(p, "mode", 0.0, 0.0, 7.0));
    const double       base      = 80.0 * js::pow(2.0, Sound_dsp::value(p, "pitch", 0.5) * 4.0);
    const double       fragment  = Sound_dsp::value(p, "fragment", 0.3);
    const double       repeat    = Sound_dsp::value(p, "repeat", 0.4);
    const double       chaos     = Sound_dsp::value(p, "chaos", 0.5);
    const double       dropout   = Sound_dsp::value(p, "dropout", 0.2);
    const double       crush     = Sound_dsp::value(p, "crush", 0.3);
    const double       rate_loss = Sound_dsp::value(p, "rate", 0.3);
    const double       chunk     = js::max(80.0, js::round((0.009 + (fragment * 0.18)) * rate));
    const double       hold      = 1.0 + js::round(rate_loss * 27.0);
    const double       steps     = js::pow(2.0, 13.0 - js::round(crush * 11.0));

    // A short, evolving source gives repeated buffers recognisable attacks and timbre
    std::vector<float>          source        = Sound_dsp::make_buffer(js::round(rate * 0.83));
    const double                source_length = static_cast<double>(source.size());
    const std::array<double, 5> notes{1.0, 1.25, 0.75, 1.5, 1.125};
    double                      source_low    = 0.0;
    for (std::size_t i = 0; i < source.size(); ++i) {
        const double t     = static_cast<double>(i) / rate;
        const double note  = js::floor(t / 0.137);
        const double local = t - (note * 0.137);
        const double f     = base * notes[static_cast<std::size_t>(note) % notes.size()];
        const double noise = (random() * 2.0) - 1.0;
        source_low += (noise - source_low) * 0.12;
        const double pluck =
            ((js::sin((tau * f) * local) + (0.35 * js::sin(((tau * f) * 2.01) * local))) + (0.18 * js::sin(((tau * f) * 3.97) * local))) *
            js::exp(-local * 18.0);
        const double transient = ((noise - source_low) * js::exp(-local * 120.0)) * 0.25;
        source[i] = js::fround((((pluck * 0.55) + transient) + (source_low * 0.24)) * js::min(1.0, local / 0.001));
    }
    const auto read = [&source, source_length](const double position) -> double {
        const double wrapped = js::mod(js::mod(position, source_length) + source_length, source_length);
        const double index   = js::floor(wrapped);
        const double mix     = wrapped - index;
        return (js::read(source, index) * (1.0 - mix)) + (js::read(source, js::mod(index + 1.0, source_length)) * mix);
    };

    double                head       = 0.0;
    double                anchor     = 0.0;
    double                speed      = 1.0;
    bool                  skip       = false;
    double                sample     = 0.0;
    double                previous   = 0.0;
    double                dc         = 0.0;
    double                scrub_low  = 0.0;
    double                data_phase = 0.0;
    std::uint32_t         data_bit   = 0;
    double                data_count = 0.0;
    std::uint32_t         shift      = js::to_uint32(1.0 + js::floor(random() * 65534.0));
    double                band_low   = 0.0;
    double                band_mid   = 0.0;
    double                band_high  = 0.0;
    std::array<double, 4> packet_gain{1.0, 1.0, 1.0, 1.0};
    std::vector<Grain>    grains;
    std::array<Partial, 6> frozen{};
    for (std::size_t n = 0; n < frozen.size(); ++n) {
        const double phase = random() * tau;
        frozen[n] = Partial{.phase = phase, .frequency = base * (1.0 + (static_cast<double>(n) * 0.51)), .gain = 0.0};
    }
    double grain_countdown = 0.0;
    double grain_origin    = 0.0;
    for (std::size_t sample_index = 0; sample_index < out.size(); ++sample_index) {
        const double i = static_cast<double>(sample_index);
        const double t = i / rate;
        const double j = js::mod(i, chunk);
        if (j == 0.0) {
            const bool fresh = (sample_index == 0) || (random() > repeat);
            skip = (sample_index > 0) && (random() < (dropout * 0.86));
            if (fresh) {
                anchor       = js::floor(random() * (source_length - chunk));
                speed        = js::pow(2.0, ((random() - 0.5) * chaos) * 2.4);
                grain_origin = anchor;
            }
            if ((mode == 0.0) || (mode == 6.0)) {
                head = anchor;
            }
            if (mode == 2.0) {
                if (fresh) {
                    head = anchor;
                }
                const double direction = (random() < 0.55) ? -1.0 : 1.0;
                speed = (direction * (0.2 + (random() * 2.8))) * (0.4 + chaos);
            }
            for (double& gain : packet_gain) {
                gain = 0.25 + (random() * 1.2);
            }
            if ((mode == 7.0) && fresh) {
                for (Partial& partial : frozen) {
                    partial.frequency = js::min(9000.0, base * (0.5 + (js::round(random() * 11.0) / 4.0)));
                    double real      = 0.0;
                    double imaginary = 0.0;
                    for (int k = 0; k < 256; ++k) {
                        const double offset   = static_cast<double>(k);
                        const double captured = read(anchor + offset);
                        const double phase    = ((tau * partial.frequency) * offset) / rate;
                        real      += captured * js::cos(phase);
                        imaginary += captured * js::sin(phase);
                    }
                    partial.gain = 0.025 + js::min(0.22, js::hypot(real, imaginary) / 128.0);
                }
            }
        }
        double value = 0.0;
        if (mode == 0.0) {
            // The device replays a stalled buffer until a fresh packet arrives
            value = read(head);
            head += speed;
            if (head >= (anchor + chunk)) {
                head = anchor;
            }
            value *= js::min(1.0, j / 16.0, (chunk - j) / 16.0);
        } else if (mode == 1.0) {
            // Crude subband coding: independent bands have damaged packet gains and precision
            const double captured = read(head);
            head      += speed * (1.0 + ((chaos * 0.45) * js::sin((tau * (8.0 + (fragment * 25.0))) * t)));
            band_low  += (captured - band_low) * 0.018;
            band_mid  += (captured - band_mid) * 0.11;
            band_high += (captured - band_high) * 0.43;
            const std::array<double, 4> bands{band_low, band_mid - band_low, band_high - band_mid, captured - band_high};
            for (std::size_t band = 0; band < bands.size(); ++band) {
                const double band_number = static_cast<double>(band);
                const double resolution  = js::pow(2.0, (3.0 + band_number) - (crush * 2.0));
                const double coded       = js::round(bands[band] * resolution) / resolution;
                value +=
                    (coded * packet_gain[band]) *
                    (0.7 + (0.3 * js::sin(((tau * ((11.0 + (band_number * 7.0)) + (chaos * 13.0))) * t) + band_number)));
            }
            value = (value * 1.7) + (((js::sin(((tau * base) * 1.43) * t) * js::abs(band_mid - band_low)) * chaos) * 0.6);
        } else if (mode == 2.0) {
            // Continuous reversible read-head motion; interpolation preserves tape-like bends
            head += speed * (1.0 + ((chaos * 0.8) * js::sin((tau * (1.5 + (fragment * 5.0))) * t)));
            const double captured = read(head);
            scrub_low += (captured - scrub_low) * js::min(0.95, 0.07 + (js::abs(speed) * 0.19));
            value = (scrub_low * 1.5) + ((((random() * 2.0) - 1.0) * 0.018) * chaos);
        } else if (mode == 3.0) {
            const double decimation = 2.0 + js::round((rate_loss * 95.0) + ((crush * 25.0) * (i / length)));
            if (js::mod(i, decimation) == 0.0) {
                const double levels   = js::pow(2.0, 8.0 - js::round(crush * 6.0));
                const double captured = read(head);
                double       word     = js::round((captured + 1.0) * levels);
                if (random() < (chaos * 0.22)) {
                    const std::uint32_t bit_index = js::to_uint32(js::floor(random() * js::max(1.0, js::round(crush * 7.0))));
                    word = static_cast<double>(static_cast<std::int32_t>(js::to_uint32(word) ^ (std::uint32_t{1} << (bit_index & 31u))));
                }
                previous = (word / levels) - 1.0;
            }
            head += 0.65 + (speed * 0.45);
            value = previous * 0.85;
        } else if (mode == 4.0) {
            // A deterministic shift register transmits binary FSK and leaking logic edges
            const double baud = js::round(rate / (100.0 + (fragment * 1700.0)));
            if (data_count-- <= 0.0) {
                shift      = ((shift >> 1) ^ ((0u - (shift & 1u)) & 0xB400u)) & 65535u;
                data_bit   = shift & 1u;
                data_count = baud;
            }
            data_phase += (tau * js::min(rate * 0.42, base * ((data_bit != 0) ? (7.3 + chaos) : 4.17))) / rate;
            const double carrier = js::sin(data_phase);
            value = ((((carrier > 0.0) ? 1.0 : -1.0) * 0.30) + (carrier * 0.22)) + (((static_cast<double>(data_bit) * 2.0) - 1.0) * 0.08);
        } else if (mode == 5.0) {
            // Several independent windowed grains overlap, with jumps and reverse fragments
            if (grain_countdown-- <= 0.0) {
                const double grain_length = js::max(100.0, js::round(chunk * (0.6 + (random() * 0.9))));
                const double grain_head   = grain_origin + (((random() - 0.5) * source_length) * chaos);
                const double grain_rate   = js::pow(2.0, ((random() - 0.5) * chaos) * 3.0);
                const double direction    = (random() < (chaos * 0.5)) ? -1.0 : 1.0;
                grains.push_back(Grain{.age = 0.0, .length = grain_length, .head = grain_head, .speed = grain_rate * direction});
                grain_countdown = js::max(30.0, js::round(grain_length / (2.5 + (repeat * 2.0))));
            }
            for (std::size_t n = grains.size(); n-- > 0;) {
                Grain&       grain  = grains[n];
                const double window = 0.5 - (0.5 * js::cos((tau * grain.age) / grain.length));
                value += (read(grain.head) * window) * 0.8;
                grain.head += grain.speed;
                if (++grain.age >= grain.length) {
                    grains.erase(grains.begin() + static_cast<std::ptrdiff_t>(n));
                }
            }
        } else if (mode == 6.0) {
            // Retrigger a complete captured phrase inside a longer packet
            const double phrase   = js::max(55.0, js::round(chunk / (1.0 + js::round(repeat * 5.0))));
            const double position = js::mod(j, phrase);
            value  = read(anchor + (position * (0.65 + (speed * 0.35)))) * js::min(1.0, position / 12.0, (phrase - position) / 12.0);
            value *= 0.6 + (0.4 * js::exp(-position / (phrase * 0.25)));
        } else {
            // Retain the measured partial levels while their phases continue across packets
            for (Partial& partial : frozen) {
                partial.phase += ((tau * partial.frequency) * (1.0 + ((chaos * 0.012) * js::sin((tau * 3.0) * t)))) / rate;
                value += js::sin(partial.phase) * partial.gain;
            }
        }
        if (js::mod(i, hold) == 0.0) {
            sample = js::round(value * steps) / steps;
        }
        // A short DC blocker prevents flipped sign bits and data pulses shifting the baseline
        dc += (sample - dc) * 0.001;
        out[sample_index] = js::fround(skip ? 0.0 : ((sample - dc) * 0.85));
    }
    return Sound_dsp::finish(std::move(out), Sound_dsp::value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
