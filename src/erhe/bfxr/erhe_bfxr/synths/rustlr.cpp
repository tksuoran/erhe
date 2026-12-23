#include "erhe_bfxr/synths/rustlr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace erhe::bfxr {

namespace {

class Material
{
public:
    double cutoff;
    double soft;
    double highpass;
    double crease;
    double stick;
    double flex;
};

constexpr std::array<Material, 6> c_materials{{
    { 4200.0, 0.35, 0.65, 0.85, 0.5,  720.0},
    {  950.0, 1.0,  0.2,  0.08, 0.15, 180.0},
    { 1900.0, 0.65, 0.32, 0.38, 1.0,  330.0},
    { 6400.0, 0.25, 0.72, 1.1,  0.6, 1150.0},
    {12500.0, 0.06, 0.92, 1.35, 0.3, 2600.0},
    { 4500.0, 0.15, 0.55, 0.5,  0.2, 1500.0}
}};

enum class Grain_shape { contact, crease };

} // anonymous namespace

// js/synths/Rustlr.js

Rustlr::Rustlr()
    : Preset_synth{"Rustlr"}
{
}

void Rustlr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    Preset_synth::set_param(name, value, locks);
    if ((name == "folds") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("folds", js::round(get_number("folds")));
    }
}

// js/audio/Rustlr_DSP.js: surface friction gathers elastic tension, then releases as slips and folds
auto Rustlr::render(Random&) const -> std::vector<float>
{
    const Params&      p          = get_params();
    const double       rate       = Sound_dsp::rate;
    const double       duration   = Sound_dsp::value(p, "duration", 0.65, 0.08, 3.0);
    const double       frames     = js::round(duration * rate);
    std::vector<float> out        = Sound_dsp::make_buffer(frames);
    const int          kind       = static_cast<int>(js::round(Sound_dsp::value(p, "material", 0.0, 0.0, 5.0)));
    const Material&    material   = c_materials[static_cast<std::size_t>(kind)];
    const int          gesture    = static_cast<int>(js::round(Sound_dsp::value(p, "gesture", 1.0, 0.0, 3.0)));
    const double       grain      = Sound_dsp::value(p, "grain", 0.45);
    const double       density    = Sound_dsp::value(p, "density", 0.5);
    const double       motion     = Sound_dsp::value(p, "motion", 0.0, -1.0, 1.0);
    const double       pressure   = Sound_dsp::value(p, "pressure", 0.5);
    const double       brightness = Sound_dsp::value(p, "brightness", 0.5);
    const double       folds      = js::round(Sound_dsp::value(p, "folds", 3.0, 1.0, 12.0));
    Random             random     = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const double       pi         = js::pi;

    const double cutoff       = ((material.cutoff * (0.22 + (brightness * 1.18))) / (1.0 + (grain * 0.65))) * (0.8 + (pressure * 0.4));
    const double filter       = 1.0 - js::exp((-2.0 * pi * cutoff) / rate);
    const double slow_filter  = 1.0 - js::exp((-2.0 * pi * js::max(60.0, cutoff * 0.13)) / rate);
    const double flex_filter  = 1.0 - js::exp((-2.0 * pi * material.flex * (0.7 + (pressure * 0.8))) / rate);
    const double grain_frames = js::max(8.0, js::round((0.0007 + (grain * grain * 0.023)) * (1.0 + material.soft) * rate));
    const double count        = js::max(8.0, js::round((duration * (48.0 + (density * 780.0))) / (1.0 + (grain * 1.4))));

    const int           cluster_count = static_cast<int>(folds) + 2;
    std::vector<double> centers;
    for (int i = 0; i < cluster_count; ++i) {
        centers.push_back((static_cast<double>(i) + 0.2 + (random() * 0.6)) / static_cast<double>(cluster_count));
    }
    const double normalizer = 1.0 / js::sqrt(1.0 + (((count * grain_frames) / frames) * 0.12));
    const double gain       = (0.24 + (pressure * 0.76)) * normalizer * 2.0;

    const auto add_grain = [&](const double start, const double length, const double strength, const Grain_shape shape) {
        double low           = 0.0;
        double slow          = 0.0;
        double flex          = 0.0;
        double previous_flex = 0.0;
        for (int j = 0; (static_cast<double>(j) < length) && ((start + static_cast<double>(j)) < frames); ++j) {
            const double noise = (random() * 2.0) - 1.0;
            low  += (noise - low) * filter;
            slow += (low - slow) * slow_filter;
            flex += (low - flex) * flex_filter;
            const double age = static_cast<double>(j) / length;
            // Compliant folds bend for longer; thin film releases abruptly
            const bool   crease  = shape == Grain_shape::crease;
            const double attack  = crease ? (0.025 + (material.soft * 0.22)) : 0.5;
            const double window  = crease
                ? (js::min(1.0, age / attack) * js::exp(-age * (5.0 - (material.soft * 2.0))))
                : (js::sin(pi * age) * js::sin(pi * age));
            const double surface = low - (slow * material.highpass);
            const double bending = ((flex - previous_flex) * rate) / (material.flex * 2.0 * pi);
            float&       sample  = out[static_cast<std::size_t>(start) + static_cast<std::size_t>(j)];
            sample = js::fround(static_cast<double>(sample) + ((surface + (crease ? (bending * (0.5 + material.soft)) : 0.0)) * window * strength));
            previous_flex = flex;
        }
    };

    for (int i = 0; static_cast<double>(i) < count; ++i) {
        double position;
        if (kind == 5) {
            // Zip teeth follow the pull's changing speed, with small seeded defects
            position = js::pow((static_cast<double>(i) + 0.25 + (random() * 0.5)) / count, 1.35 - (motion * 0.35));
        } else {
            const double center = centers[static_cast<std::size_t>(js::floor(random() * static_cast<double>(cluster_count)))];
            const double first  = random();
            const double second = random();
            position = js::max(0.0, js::min(0.96, center + ((first + second - 1.0) * (0.035 + (density * 0.24)))));
        }
        const double length   = js::max(6.0, js::round(grain_frames * (0.45 + (random() * 1.1))));
        const double start    = js::round(position * (frames - length));
        const double strength = gain * (0.16 + (random() * 0.3)) * ((kind == 5) ? 1.4 : 1.0);
        add_grain(js::max(0.0, start), length, strength, Grain_shape::contact);
    }
    for (int fold = 0; static_cast<double>(fold) < folds; ++fold) {
        const double position = (static_cast<double>(fold) + 0.3 + (random() * 0.45)) / folds;
        const double length   = js::max(8.0, js::round((0.003 + (grain * 0.022) + (material.soft * 0.016)) * rate * (0.65 + (random() * 0.65))));
        const double start    = js::max(0.0, js::round(position * (frames - length)));
        const double strength = gain * (0.42 + (random() * 0.45)) * material.crease;
        add_grain(start, length, strength, Grain_shape::crease);
    }

    // Elastic loading and release modulate the friction; pressure raises the breakaway force and lengthens a slip
    const double slip_loss     = js::exp(-1.0 / ((0.0015 + (material.soft * 0.017)) * (0.6 + pressure) * rate));
    double       friction      = 0.0;
    double       friction_slow = 0.0;
    double       shear         = 0.0;
    double       slip          = 0.0;
    double       motion_low    = 0.0;
    double       breakaway     = 0.7 + (random() * 0.6);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double position = static_cast<double>(i) / (frames - 1.0);
        const double arch     = js::max(0.0, js::sin(pi * position));
        friction      += ((random() * 2.0) - 1.0 - friction) * filter;
        friction_slow += (friction - friction_slow) * slow_filter;
        motion_low    += ((random() * 2.0) - 1.0 - motion_low) * 0.0012;
        const double speed = (0.3 + js::pow(arch, 0.6)) * (0.7 + js::min(0.8, js::abs(motion_low) * 12.0));
        shear += ((speed * (30.0 + (density * 130.0))) / rate) / (0.6 + (pressure * material.stick * 2.0));
        if (shear > breakaway) {
            shear -= breakaway;
            slip += 0.45 + (pressure * material.stick * 1.5);
            breakaway = 0.65 + (random() * 0.8);
        }
        slip *= slip_loss;
        const double bed = (friction - (friction_slow * material.highpass)) * gain * (0.07 + (density * 0.12))
            * (0.6 + (material.soft * 1.3)) * speed * (0.45 + (material.stick * slip) + (shear * 0.35));
        double envelope;
        if (gesture == 0) {
            envelope = js::pow(arch, 0.35) * js::exp(-position * 4.5) * 2.0;
        } else if (gesture == 1) {
            envelope = js::pow(arch, 0.7) * (0.55 + (0.45 * js::abs(js::sin(pi * 2.0 * position))));
        } else if (gesture == 2) {
            envelope = js::pow(arch, 0.45);
        } else {
            envelope = js::pow(arch, 0.5) * (0.2 + (0.8 * js::abs(js::sin(pi * folds * position))));
        }
        const double travel = js::exp((motion * (position - 0.5) * 5.0) - (js::abs(motion) * 1.4));
        out[i] = js::fround((static_cast<double>(out[i]) + bed) * envelope * travel);
    }
    return Sound_dsp::finish(std::move(out), Sound_dsp::value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
