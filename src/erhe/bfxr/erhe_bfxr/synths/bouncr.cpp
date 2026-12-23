#include "erhe_bfxr/synths/bouncr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace erhe::bfxr {

namespace {

// js/audio/Bouncr_DSP.js

class Body
{
public:
    double                pitch;
    double                decay;
    double                hard;
    std::array<double, 4> ratios;
};

class Surface
{
public:
    double                pitch;
    double                decay;
    double                hard;
    double                ring;
    std::array<double, 4> ratios;
};

// Frequency, decay, stiffness and inharmonic partials of each body
constexpr std::array<Body, 5> c_objects{{
    {.pitch = 0.55, .decay = 0.041, .hard = 0.22, .ratios = {1.0, 1.97, 3.17, 4.8 }},
    {.pitch = 1.0,  .decay = 0.030, .hard = 0.64, .ratios = {1.0, 2.43, 4.13, 6.27}},
    {.pitch = 2.5,  .decay = 0.16,  .hard = 1.0,  .ratios = {1.0, 1.47, 2.71, 4.09}},
    {.pitch = 3.3,  .decay = 0.10,  .hard = 0.95, .ratios = {1.0, 2.76, 5.4,  8.13}},
    {.pitch = 0.72, .decay = 0.025, .hard = 0.86, .ratios = {1.0, 1.91, 3.47, 5.31}}
}};

constexpr std::array<Surface, 6> c_surfaces{{
    {.pitch = 260.0, .decay = 0.022, .hard = 0.95,  .ring = 0.30, .ratios = {1.0, 1.61, 2.83, 4.41}},
    {.pitch = 135.0, .decay = 0.075, .hard = 0.6,   .ring = 0.72, .ratios = {1.0, 2.18, 3.72, 5.41}},
    {.pitch = 330.0, .decay = 0.26,  .hard = 0.93,  .ring = 0.85, .ratios = {1.0, 1.59, 2.32, 3.79}},
    {.pitch = 710.0, .decay = 0.18,  .hard = 1.0,   .ring = 0.70, .ratios = {1.0, 1.71, 3.04, 4.93}},
    {.pitch = 78.0,  .decay = 0.017, .hard = 0.16,  .ring = 0.18, .ratios = {1.0, 1.83, 2.81, 4.18}},
    {.pitch = 90.0,  .decay = 0.016, .hard = 0.035, .ring = 0.15, .ratios = {1.0, 2.11, 3.43, 4.72}}
}};

class Mode
{
public:
    double frequency;
    double phase;
    double decay;
    double gain;
};

} // anonymous namespace

// js/synths/Bouncr.js

Bouncr::Bouncr()
    : Preset_synth{"Bouncr"}
{
}

void Bouncr::apply_params(const Params& params, const Locks locks)
{
    constexpr std::array<std::string_view, 10> old_keys{
        "masterVolume", "seed", "material", "duration", "count", "bounce", "gravity", "size", "hardness", "spin"
    };
    if (std::ranges::all_of(old_keys, [&params](const std::string_view key) { return params.contains(key); })) {
        for (const std::string_view key : {"surface", "force", "tail"}) {
            if (!params.contains(key)) {
                set_param(key, param_default(key), locks);
            }
        }
    }
    Preset_synth::apply_params(params, locks);
}

void Bouncr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    const double* const number = value.find_number();
    if ((name == "count") && (number != nullptr) && js::is_finite(*number)) {
        Preset_synth::set_param(name, js::round(*number), locks);
        return;
    }
    Preset_synth::set_param(name, value, locks);
}

// Coupled object and surface modes are excited by the same finite contact pulse
auto Bouncr::render(Random&) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       tau      = js::pi * 2.0;
    const double       rate     = Sound_dsp::rate;
    const double       duration = Sound_dsp::value(p, "duration", 2.0, 0.2, 5.0);
    std::vector<float> out      = Sound_dsp::make_buffer(js::round(rate * duration));
    const int          frames   = static_cast<int>(out.size());
    Random             random   = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const int          material = static_cast<int>(js::round(Sound_dsp::value(p, "material", 0.0, 0.0, 4.0)));
    const int          surface  = static_cast<int>(js::round(Sound_dsp::value(p, "surface", 0.0, 0.0, 5.0)));
    const int          count    = static_cast<int>(js::round(Sound_dsp::value(p, "count", 1.0, 1.0, 20.0)));
    const double       bounce   = Sound_dsp::value(p, "bounce", 0.65);
    const double       gravity  = Sound_dsp::value(p, "gravity", 0.5);
    const double       size     = Sound_dsp::value(p, "size", 0.5);
    const double       hardness = Sound_dsp::value(p, "hardness", 0.6);
    const double       spin     = Sound_dsp::value(p, "spin", 0.0);
    const double       force    = Sound_dsp::value(p, "force", 0.65);
    const double       tail     = Sound_dsp::value(p, "tail", 0.4);

    const Body&    object      = c_objects[static_cast<std::size_t>(material)];
    const Surface& target      = c_surfaces[static_cast<std::size_t>(surface)];
    const double   stiffness   = js::sqrt(object.hard * target.hard) * (0.18 + (hardness * 0.82));
    const double   transfer    = 0.15 + (target.hard * 0.85);
    const double   decay_scale = (0.3 + (tail * 2.7)) * (0.75 + (force * 0.5));
    const double   base        = (95.0 + (790.0 * js::pow(1.0 - size, 2.0))) * object.pitch;
    double         time        = 0.012;
    double         gap         = js::min(duration * 0.42, 0.18 + (0.45 * (1.0 - gravity)));
    for (int hit = 0; hit < count; ++hit) {
        const int start = static_cast<int>(js::round(time * rate));
        if (start >= frames) {
            break;
        }
        const double strength      = (0.18 + (force * 0.82)) * js::pow(0.53 + (bounce * 0.43), static_cast<double>(hit)) * (0.94 + (random() * 0.06));
        const double contact       = (0.0008 + ((1.0 - stiffness) * 0.013)) / (0.65 + (force * 0.8));
        const double object_decay  = object.decay * decay_scale * (0.3 + (transfer * 0.7)) * (0.75 + (bounce * 0.35));
        const double surface_decay = target.decay * decay_scale * (0.8 + (size * 0.5));
        const double detune        = 1.0 + ((random() - 0.5) * (0.025 + (spin * 0.07)));
        std::array<Mode, 8> modes{};
        for (std::size_t mode = 0; mode < 4; ++mode) {
            const double index = static_cast<double>(mode);
            modes[mode * 2] = Mode{
                .frequency = js::min(rate * 0.42, base * object.ratios[mode] * detune),
                .phase     = 0.0,
                .decay     = object_decay / (1.0 + (index * (0.2 + ((1.0 - hardness) * 0.4)))),
                .gain      = (transfer * 0.72 * js::pow(stiffness + 0.18, index * 0.48)) / (1.0 + (index * 0.8))
            };
            const double surface_frequency = js::min(rate * 0.42, target.pitch * (1.6 - size) * target.ratios[mode] * (0.97 + (random() * 0.06)));
            modes[(mode * 2) + 1] = Mode{
                .frequency = surface_frequency,
                .phase     = 0.0,
                .decay     = surface_decay / (1.0 + (index * 0.48)),
                .gain      = (target.ring * 0.72 * js::pow(stiffness + 0.12, index * 0.6)) / (1.0 + index)
            };
        }
        // A broad soft contact cannot excite modes faster than its pressure pulse
        for (Mode& mode : modes) {
            mode.gain /= 1.0 + js::pow(mode.frequency * contact * 0.4, 2.0);
        }
        const int end = static_cast<int>(
            js::min(
                static_cast<double>(frames),
                static_cast<double>(start) + js::ceil(js::max(contact * 10.0, js::max(object_decay, surface_decay) * 7.0) * rate)
            )
        );
        double       low        = 0.0;
        double       rub        = 0.0;
        double       absorbed   = 0.0;
        const double tone       = 1.0 - js::exp((-tau * (100.0 + (stiffness * 11000.0))) / rate);
        const double absorption = 1.0 - js::exp((-tau * (100.0 + (js::pow(target.hard, 2.0) * 14000.0))) / rate);
        for (int i = start; i < end; ++i) {
            const double t      = static_cast<double>(i - start) / rate;
            const double attack = js::min(1.0, t / (0.00025 + (contact * 0.3)));
            const double noise  = (random() * 2.0) - 1.0;
            low += (noise - low) * tone;
            rub += (noise - rub) * 0.08;
            double body = 0.0;
            for (Mode& mode : modes) {
                // Integrating instantaneous frequency gives a smooth compressed-rubber release
                const double bend = (material == 0) ? (1.0 + ((0.2 + (force * 0.65)) * js::exp(-t / (contact * 2.5)))) : 1.0;
                mode.phase += (tau * mode.frequency * bend) / rate;
                body += js::sin(mode.phase) * mode.gain * js::exp(-t / mode.decay);
            }
            const double contact_noise = low * (0.18 + (stiffness * 0.6)) * js::exp(-t / contact);
            const double scatter       = ((surface == 4) ? 0.6 : ((surface == 0) ? 0.16 : 0.04)) * low * js::exp(-t / (0.014 + (tail * 0.035)));
            const double scrape        =
                rub * spin * 0.6 * js::exp(-t / (0.025 + (spin * 0.08))) * (0.65 + (0.35 * js::sin(tau * (110.0 + (random() * 30.0)) * t)));
            absorbed += ((body + contact_noise + scatter + scrape) - absorbed) * absorption;
            const std::size_t index = static_cast<std::size_t>(i);
            out[index] = js::fround(static_cast<double>(out[index]) + (absorbed * strength * attack));
        }
        time += gap;
        gap = js::max(0.006, gap * (0.4 + (bounce * 0.54)) * (1.0 - (spin * 0.12)));
    }
    return Sound_dsp::finish(std::move(out), Sound_dsp::value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
