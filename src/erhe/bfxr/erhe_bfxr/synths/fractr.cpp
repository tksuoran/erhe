#include "erhe_bfxr/synths/fractr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace erhe::bfxr {

namespace {

// js/audio/Fractr_DSP.js

class Material
{
public:
    double                pitch;
    double                ring;
    double                noise;
    double                cutoff;
    double                grit;
    std::array<double, 3> ratios;
};

constexpr std::array<Material, 8> c_materials{{
    {.pitch = 1.65, .ring = 0.22,  .noise = 1.7,   .cutoff = 11000.0, .grit = 0.28, .ratios = {1.0, 2.71,  4.83 }}, // Glass
    {.pitch = 0.84, .ring = 0.15,  .noise = 2.1,   .cutoff = 6500.0,  .grit = 0.6,  .ratios = {1.0, 1.91,  3.77 }}, // Ice
    {.pitch = 1.05, .ring = 1.75,  .noise = 0.025, .cutoff = 10000.0, .grit = 0.0,  .ratios = {1.0, 1.505, 2.014}}, // Crystal
    {.pitch = 0.17, .ring = 0.08,  .noise = 3.8,   .cutoff = 1700.0,  .grit = 1.0,  .ratios = {1.0, 1.63,  2.42 }}, // Stone
    {.pitch = 1.0,  .ring = 0.6,   .noise = 0.015, .cutoff = 10000.0, .grit = 0.0,  .ratios = {1.0, 2.0,   4.0  }}, // Pixel
    {.pitch = 0.65, .ring = 0.26,  .noise = 1.8,   .cutoff = 7000.0,  .grit = 0.42, .ratios = {1.0, 2.39,  5.17 }}, // Armor
    {.pitch = 0.39, .ring = 0.1,   .noise = 2.8,   .cutoff = 3800.0,  .grit = 0.45, .ratios = {1.0, 1.82,  3.03 }}, // Bone
    {.pitch = 0.55, .ring = 0.015, .noise = 2.8,   .cutoff = 5100.0,  .grit = 0.65, .ratios = {1.0, 1.77,  3.11 }}  // Biscuit
}};

class Contact
{
public:
    double sample;
    double strength;
};

class Rotator
{
public:
    double c;
    double s;
};

// Clamps the fallback too, unlike Sound_dsp::value()
[[nodiscard]] auto value(const Params& params, const std::string_view name, const double fallback, const double low = 0.0, const double high = 1.0) -> double
{
    const double number = params.get_number(name);
    return Sound_dsp::clamp(js::is_finite(number) ? number : fallback, low, high);
}

} // anonymous namespace

// js/synths/Fractr.js

Fractr::Fractr()
    : Preset_synth{"Fractr"}
{
    add_generator("generate_pixel_disintegrate", [this](Random& math_random) { generate_pixel_disintegrate(math_random); });
}

void Fractr::randomize_params(Random& math_random)
{
    const std::vector<Recipe>& recipes = get_definition().recipes;
    generate_recipe(recipes[static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(recipes.size())))].id, math_random);
}

// Old saves and external callers can retain the original ID without a Pixel button
void Fractr::generate_pixel_disintegrate(Random& math_random)
{
    generate_recipe("crystal_break", math_random);
    set_param("material", 4.0, Locks::respect);
}

void Fractr::generate_recipe(const std::string_view id, Random& math_random)
{
    if (id == "pixel_disintegrate") {
        generate_pixel_disintegrate(math_random);
        return;
    }
    Preset_synth::generate_recipe(id, math_random);
}

// Complete older snapshots get defaults for the controls they never stored; a partial edit does not
void Fractr::apply_params(const Params& params, const Locks locks)
{
    constexpr std::array<std::string_view, 10> old_keys{
        "masterVolume", "seed", "material", "duration", "fragments", "fragmentSize", "spread", "decay", "gravity", "bounce"
    };
    if (std::ranges::all_of(old_keys, [&params](const std::string_view key) { return params.contains(key); })) {
        for (const std::string_view key : {"stress", "fracture", "shards"}) {
            if (!params.contains(key)) {
                set_param(key, param_default(key), locks);
            }
        }
    }
    Preset_synth::apply_params(params, locks);
}

void Fractr::set_param(const std::string_view name, const Parameter_value& value, const Locks locks)
{
    const double* const number = value.find_number();
    if ((name == "material") && (number != nullptr) && (*number == 4.0)) {
        if (!((locks == Locks::respect) && is_lock_set(name))) {
            write_param("material", 4.0);
        }
        return;
    }
    Preset_synth::set_param(name, value, locks);
    if ((name == "fragments") && !((locks == Locks::respect) && is_lock_set(name))) {
        write_param("fragments", js::round(get_number("fragments")));
    }
}

// A shower of brief fracture bursts, then rough shard contacts; only Crystal and Pixel sustain tuned modes
auto Fractr::render(Random&) const -> std::vector<float>
{
    const Params&      p              = get_params();
    const double       rate           = Sound_dsp::rate;
    Random             random         = Sound_dsp::rng(value(p, "seed", 0.5));
    const double       duration       = value(p, "duration", 1.8, 0.15, 6.0);
    std::vector<float> output         = Sound_dsp::make_buffer(js::round(duration * rate));
    const int          frames         = static_cast<int>(output.size());
    const int          material_index = static_cast<int>(js::round(value(p, "material", 0.0, 0.0, 7.0)));
    const Material&    material       = c_materials[static_cast<std::size_t>(material_index)];
    const bool         tuned          = (material_index == 2) || (material_index == 4);
    const double       fragments      = js::round(value(p, "fragments", 32.0, 3.0, 96.0));
    const double       size           = value(p, "fragmentSize", 0.4);
    const double       spread         = value(p, "spread", 0.6);
    const double       stress         = value(p, "stress", 0.4);
    const double       fracture       = value(p, "fracture", 0.75);
    const double       decay          = value(p, "decay", 0.4);
    const double       gravity        = value(p, "gravity", 0.5);
    const double       bounce         = value(p, "bounce", 0.4);
    const double       cascade_time   = duration * (0.012 + (spread * 0.72)) * (1.0 - (gravity * 0.6));
    const double       gain           = (1.45 * value(p, "shards", 0.35)) / js::pow(fragments, 0.3);
    const double       tau            = 2.0 * js::pi;
    const int          bounce_count   = static_cast<int>(js::round(bounce * 4.0));

    for (int shard = 0; static_cast<double>(shard) < fragments; ++shard) {
        const double shard_size = js::max(0.0, js::min(1.0, size + ((random() - 0.5) * 0.26)));
        const double progress   = (static_cast<double>(shard) + (random() * 0.65)) / fragments;
        double       time       = 0.006 + (cascade_time * js::pow(progress, 0.75 + (0.7 * gravity)));
        if (material_index == 4) {
            time = (js::round(time * 48.0) / 48.0) + 0.006;
        }
        const int start     = static_cast<int>(js::round(time * rate));
        double    frequency = 2700.0 * js::pow(2.0, -shard_size * 4.5) * material.pitch * (0.65 + (0.7 * random()));
        if (material_index == 4) {
            frequency = 110.0 * js::pow(2.0, js::round(12.0 * js::log2(frequency / 110.0)) / 12.0);
        }
        const double ring_time    = (0.006 + (decay * 0.23)) * material.ring * (0.8 + (random() * 0.4));
        const double contact_time = tuned ? 0.0025 : (0.0018 + ((0.004 + (decay * 0.025)) * (0.4 + shard_size) * (0.7 + material.grit)));
        const double noise_radius = js::exp(-1.0 / (rate * contact_time));
        const double crack_radius = js::exp(-1.0 / (rate * (0.0003 + (shard_size * 0.00065))));
        const double cutoff       = material.cutoff * js::pow(2.0, -shard_size * 1.6);
        const double dust_filter  = 1.0 - js::exp((-tau * cutoff) / rate);
        const double body_filter  = 1.0 - js::exp((-tau * (130.0 + (1700.0 * (1.0 - shard_size) * material.pitch))) / rate);
        const double strength     = gain * (0.55 + (random() * 0.65)) * (1.0 - (progress * 0.3));
        const double flight       = (0.045 + (0.34 * (1.0 - gravity))) * (0.4 + (0.6 * shard_size));

        std::array<Contact, 5> contacts{};
        std::size_t            contact_count = 0;
        contacts[contact_count++] = Contact{.sample = static_cast<double>(start), .strength = strength};
        double next_time     = time;
        double next_flight   = flight;
        double next_strength = strength;
        for (int j = 0; j < bounce_count; ++j) {
            next_time     += next_flight;
            next_flight   *= 0.43 + (bounce * 0.24);
            next_strength *= 0.27 + (bounce * 0.42);
            contacts[contact_count++] = Contact{.sample = js::round(next_time * rate), .strength = next_strength};
        }
        const int end = static_cast<int>(
            js::min(
                static_cast<double>(frames),
                contacts[contact_count - 1].sample + js::round(js::max(ring_time, contact_time) * 7.0 * rate)
            )
        );
        std::array<Rotator, 3> modes{};
        for (std::size_t index = 0; index < modes.size(); ++index) {
            const double angle  = (tau * js::min(11000.0, frequency * material.ratios[index])) / rate;
            const double radius = js::exp(-(1.0 + (static_cast<double>(index) * 0.55)) / (ring_time * rate));
            modes[index] = Rotator{.c = js::cos(angle) * radius, .s = js::sin(angle) * radius};
        }
        // Unrolled three-mode rotators keep the busiest cascades cheap
        const Rotator a = modes[0];
        const Rotator b = modes[1];
        const Rotator c = modes[2];
        double      ar               = 0.0;
        double      ai               = 0.0;
        double      br               = 0.0;
        double      bi               = 0.0;
        double      cr               = 0.0;
        double      ci               = 0.0;
        double      noise_envelope   = 0.0;
        std::size_t next_contact     = 0;
        double      dust             = 0.0;
        double      body             = 0.0;
        double      crack_envelope   = 0.0;
        int         crack_left       = 0;
        double      next_crack       = 0.0;
        double      contact_strength = 0.0;
        for (int i = start; i < end; ++i) {
            const double position = static_cast<double>(i);
            if ((next_contact < contact_count) && (position == contacts[next_contact].sample)) {
                const double hit       = contacts[next_contact++].strength;
                const double mode_gain = tuned ? 1.0 : 0.12;
                ar += hit * mode_gain;
                br += hit * mode_gain * 0.44;
                cr += hit * mode_gain * 0.24;
                noise_envelope += hit * material.noise * (tuned ? 1.0 : 0.58);
                // An initial split has several tiny failures; later contacts scrape once
                contact_strength = hit;
                crack_left       = tuned ? 0 : ((next_contact == 1) ? (3 + static_cast<int>(js::round(shard_size * 4.0))) : 1);
                next_crack       = position;
            }
            if ((crack_left > 0) && (position == next_crack)) {
                crack_envelope += contact_strength * (0.5 + (random() * 0.9));
                next_crack += 5.0 + js::round(random() * (25.0 + (shard_size * 100.0)));
                --crack_left;
            }
            const double an = (ar * a.c) - (ai * a.s);
            ai = (ar * a.s) + (ai * a.c);
            ar = an;
            const double bn = (br * b.c) - (bi * b.s);
            bi = (br * b.s) + (bi * b.c);
            br = bn;
            const double cn = (cr * c.c) - (ci * c.s);
            ci = (cr * c.s) + (ci * c.c);
            cr = cn;
            const double noise = (random() * 2.0) - 1.0;
            dust += (noise - dust) * dust_filter;
            body += (noise - body) * body_filter;
            const double      rough = dust + (body * material.grit);
            const std::size_t index = static_cast<std::size_t>(i);
            output[index] = js::fround(
                static_cast<double>(output[index]) +
                (((ar + br + cr) * 0.52) + (rough * noise_envelope) + ((dust - (body * 0.5)) * crack_envelope))
            );
            noise_envelope *= noise_radius;
            crack_envelope *= crack_radius;
        }
    }

    // The parent object fails before its loose fragments land: bipolar stress releases of
    // finite width, branching in time, with a slower mass response underneath
    Random                          structural_random = Sound_dsp::rng((value(p, "seed", 0.5) * 0.79) + 0.137);
    const double                    split_time        = 0.011 + (stress * 0.029);
    constexpr std::array<double, 8> widths{0.00012, 0.00065, 0.0002, 0.0022, 0.00015, 0.00023, 0.0011, 0.00022};
    constexpr std::array<double, 8> masses{0.06, 0.9, 0.08, 1.0, 0.02, 0.35, 1.3, 0.15};
    const double                    mass       = masses[static_cast<std::size_t>(material_index)];
    const double                    width      = widths[static_cast<std::size_t>(material_index)] * (0.7 + (size * 0.8));
    const double                    split_gain = fracture * (tuned ? 0.25 : ((material_index == 7) ? 2.2 : 3.4));
    const int                       branches   = static_cast<int>(
        (material_index == 7)
            ? (34.0 + js::round(size * 28.0))
            : ((material_index == 6) ? 5.0 : (7.0 + js::round(size * 9.0)))
    );
    for (int branch = 0; branch < branches; ++branch) {
        const double u           = static_cast<double>(branch) / static_cast<double>(branches);
        const double branch_span =
            (material_index == 7) ? (0.065 + (stress * 0.07)) :
            (material_index == 6) ? 0.017 :
            (material_index == 1) ? (0.045 + (stress * 0.025)) :
            (0.022 + (stress * 0.035));
        double delay = 0.0;
        if (branch != 0) {
            delay = 0.001 + (js::pow(u, 1.6) * branch_span * (0.75 + (structural_random() * 0.5)));
        }
        const int    start   = static_cast<int>(js::round((split_time + delay) * rate));
        const double release = width * (0.7 + (structural_random() * 0.9));
        const double weight  = split_gain * ((branch == 0) ? 1.0 : (0.25 + (0.4 * (1.0 - u)))) * (0.75 + (structural_random() * 0.5));
        const int    length  = static_cast<int>(
            js::min(static_cast<double>(frames - start), js::round(((release * 9.0) + (0.009 * mass)) * rate))
        );
        double       grit_low  = 0.0;
        double       mass_grit = 0.0;
        const double grit_rate = 1.0 - js::exp((-tau * material.cutoff * 0.55) / rate);
        for (int j = 0; j < length; ++j) {
            const double t = static_cast<double>(j) / rate;
            const double q = t / release;
            grit_low += grit_rate * ((structural_random() * 2.0) - 1.0 - grit_low);
            const double tensile = (1.0 - q) * js::exp(-q);
            const double tearing = grit_low * js::exp(-t / (release * 3.0)) * 0.55;
            const double body_q  = t / (0.002 + (mass * 0.004));
            mass_grit += 0.12 * ((structural_random() * 2.0) - 1.0 - mass_grit);
            const double body =
                ((1.0 - body_q) + (mass_grit * (((material_index == 3) || (material_index == 6)) ? 6.0 : 1.2))) *
                js::exp(-body_q) * mass * 0.95;
            const std::size_t index = static_cast<std::size_t>(start + j);
            output[index] = js::fround(static_cast<double>(output[index]) + (weight * (tensile + tearing + body)));
        }
    }
    if (!tuned && (stress > 0.0)) {
        // Intermittent pre-failure strain; no ringing musical mode
        double    slow = 0.0;
        double    fast = 0.0;
        const int end  = static_cast<int>(js::min(static_cast<double>(frames), js::round(split_time * rate)));
        for (int i = static_cast<int>(js::round(0.005 * rate)); i < end; ++i) {
            const double u     = static_cast<double>(i) / static_cast<double>(end);
            const double noise = (structural_random() * 2.0) - 1.0;
            slow += 0.006 * (noise - slow);
            fast += 0.055 * (noise - fast);
            const double      stutter = js::pow(0.5 + (0.5 * js::sin(u * (36.0 + (static_cast<double>(material_index) * 9.0)))), 5.0);
            const std::size_t index   = static_cast<std::size_t>(i);
            output[index] = js::fround(static_cast<double>(output[index]) + ((fast - slow) * stutter * stress * u * 2.5));
        }
    }
    return Sound_dsp::finish(std::move(output), value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
