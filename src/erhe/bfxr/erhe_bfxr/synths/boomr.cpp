#include "erhe_bfxr/synths/boomr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace erhe::bfxr {

namespace {

// js/audio/Boomr_DSP.js

class Release_type
{
public:
    double front;
    double gas;
    double body;
    double decay;
    double brightness;
};

constexpr std::array<Release_type, 8> c_types{{
    {.front = 1.0,  .gas = 1.0,  .body = 1.0,  .decay = 1.0,  .brightness = 1.0 },
    {.front = 0.55, .gas = 1.3,  .body = 0.8,  .decay = 1.75, .brightness = 0.65},
    {.front = 1.5,  .gas = 0.2,  .body = 1.6,  .decay = 1.5,  .brightness = 0.08},
    {.front = 1.1,  .gas = 0.65, .body = 1.8,  .decay = 1.45, .brightness = 0.4 },
    {.front = 0.7,  .gas = 0.65, .body = 1.5,  .decay = 0.8,  .brightness = 0.5 },
    {.front = 0.6,  .gas = 0.5,  .body = 0.22, .decay = 0.2,  .brightness = 1.5 },
    {.front = 0.35, .gas = 1.6,  .body = 0.3,  .decay = 2.0,  .brightness = 2.5 },
    {.front = 0.9,  .gas = 0.15, .body = 2.2,  .decay = 0.55, .brightness = 0.15}
}};

class Event
{
public:
    double time;
    double gain;
};

[[nodiscard]] auto coefficient(const double hz) -> double
{
    const double tau = 2.0 * js::pi;
    return 1.0 - js::exp((-tau * hz) / Sound_dsp::rate);
}

void add(std::vector<float>& buffer, const int index, const double x)
{
    float& sample = buffer[static_cast<std::size_t>(index)];
    sample = js::fround(static_cast<double>(sample) + x);
}

} // anonymous namespace

// js/synths/Boomr.js

Boomr::Boomr()
    : Preset_synth{"Boomr"}
{
}

void Boomr::randomize_params(Random& math_random)
{
    const std::vector<Recipe>& recipes = get_definition().recipes;
    generate_recipe(recipes[static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(recipes.size())))].id, math_random);
}

// Complete older snapshots get defaults for the controls they never stored; a partial edit does not
void Boomr::apply_params(const Params& params, const Locks locks)
{
    constexpr std::array<std::string_view, 10> old_keys{
        "masterVolume", "seed", "duration", "size", "pressure", "blast", "debris", "spread", "tail", "muffle"
    };
    if (std::ranges::all_of(old_keys, [&params](const std::string_view key) { return params.contains(key); })) {
        for (const std::string_view key : {"mechanism", "space", "gas", "aftershock", "rubbleSize"}) {
            if (!params.contains(key)) {
                set_param(key, param_default(key), locks);
            }
        }
    }
    Preset_synth::apply_params(params, locks);
}

// Pressure, turbulent gas, ground/shell transmission and diffuse reflections
auto Boomr::render(Random&) const -> std::vector<float>
{
    const Params&      p         = get_params();
    const double       rate      = Sound_dsp::rate;
    const double       duration  = Sound_dsp::value(p, "duration", 1.5, 0.12, 5.0);
    std::vector<float> out       = Sound_dsp::make_buffer(js::round(rate * duration));
    const int          frames    = static_cast<int>(out.size());
    const double       size      = Sound_dsp::value(p, "size", 0.5);
    const double       pressure  = Sound_dsp::value(p, "pressure", 0.7);
    const double       blast     = Sound_dsp::value(p, "blast", 0.65);
    const double       debris    = Sound_dsp::value(p, "debris", 0.35);
    const double       spread    = Sound_dsp::value(p, "spread", 0.5);
    const double       tail      = Sound_dsp::value(p, "tail", 0.45);
    const double       muffle    = Sound_dsp::value(p, "muffle", 0.15);
    const int          mechanism = static_cast<int>(js::round(Sound_dsp::value(p, "mechanism", 0.0, 0.0, 7.0)));
    const double       space     = Sound_dsp::value(p, "space", 0.25);
    Random             random    = Sound_dsp::rng(Sound_dsp::value(p, "seed", 0.5));
    const double       tau       = 2.0 * js::pi;

    const Release_type& type        = c_types[static_cast<std::size_t>(mechanism)];
    const double        gas         = Sound_dsp::value(p, "gas", 0.25);
    const double        aftershock  = Sound_dsp::value(p, "aftershock", 0.25);
    const double        rubble_size = Sound_dsp::value(p, "rubbleSize", 0.5);

    std::array<Event, 6> events{};
    std::size_t          event_count = 0;
    events[event_count++] = Event{.time = (mechanism == 7) ? (0.08 + (size * 0.07)) : 0.007, .gain = 1.0};
    if (mechanism == 4) {
        for (int j = 0; j < 5; ++j) {
            const double index = static_cast<double>(j);
            const double time  = duration * (0.12 + (index * 0.12)) * (0.8 + (random() * 0.3));
            events[event_count++] = Event{.time = time, .gain = 0.75 - (index * 0.09)};
        }
    }
    if (mechanism == 2) {
        for (int j = 0; j < 3; ++j) {
            const double index = static_cast<double>(j);
            events[event_count++] = Event{
                .time = 0.06 + ((0.1 + (size * 0.18)) * js::pow(1.42, index)),
                .gain = 0.44 * js::pow(0.63, index)
            };
        }
    }
    const double pressure_decay = (0.024 + (size * 0.18)) * type.decay;
    const double gas_decay      = (0.022 + (duration * (0.045 + (tail * 0.28)))) * type.decay;
    const double front_time     = (0.0014 + (size * 0.01)) * ((mechanism == 2) ? 2.5 : ((mechanism == 5) ? 0.45 : 1.0));
    const double low_rate       = coefficient(40.0 + (120.0 * (1.0 - size)));
    const double mid_rate       = coefficient(200.0 + (650.0 * (1.0 - size)));
    const double dc_rate        = coefficient(15.0);
    const double motion_rate    = coefficient(4.0 + (10.0 * (1.0 - size)));
    for (std::size_t event_index = 0; event_index < event_count; ++event_index) {
        const Event& event       = events[event_index];
        const int    start       = static_cast<int>(js::round(event.time * rate));
        double       low         = 0.0;
        double       mid         = 0.0;
        double       high        = 0.0;
        double       dc          = 0.0;
        double       drift       = 0.0;
        double       wind        = 0.0;
        double       gas_low     = 0.0;
        double       gas_dc      = 0.0;
        double       shell_phase = 0.0;
        for (int i = start; i < frames; ++i) {
            const double t  = static_cast<double>(i - start) / rate;
            const double n  = (random() * 2.0) - 1.0;
            const double n2 = (random() * 2.0) - 1.0;
            low     += low_rate * (n - low);
            mid     += mid_rate * (n - mid);
            dc      += dc_rate * (low - dc);
            drift   += motion_rate * (n2 - drift);
            gas_low += low_rate * (n2 - gas_low);
            gas_dc  += dc_rate * (gas_low - gas_dc);
            const double cooling   = js::exp(-t / (gas_decay * 0.65));
            const double high_rate = coefficient(140.0 + ((650.0 + (8500.0 * js::pow(1.0 - size, 2.0))) * type.brightness * cooling));
            high += high_rate * (n2 - high);
            wind += coefficient(85.0 + (260.0 * cooling)) * (n2 - wind);
            const double q              = t / front_time;
            const double front          = (1.0 - q) * js::exp(-q);
            const double pressure_body  = (low - dc) * 5.5 * js::exp(-t / pressure_decay);
            const double gas_attack     = (mechanism == 1) ? (1.0 - js::exp(-t / (0.026 + (size * 0.08)))) : (1.0 - js::exp(-t / 0.002));
            const double billow         = 0.8 + (js::abs(drift) * 6.0);
            const double plume          = (((high - wind) * 0.65) + (wind * 3.2)) * js::exp(-t / gas_decay) * gas_attack * billow;
            const double rolling_source = (mechanism == 1) ? (gas_low - gas_dc) : (low - dc);
            const double roll           =
                rolling_source * 4.2 * js::exp(-t / (0.05 + (duration * (0.08 + (tail * 0.25))))) * (1.0 - js::exp(-t / 0.028));
            double transmission = 0.0;
            if (mechanism == 1) {
                // A short hollow fuel container flexing as it opens
                shell_phase += (tau * (95.0 + (170.0 * (1.0 - size))) * (1.0 - (0.14 * (1.0 - js::exp(-t / 0.04))))) / rate;
                transmission = (js::sin(shell_phase) + (0.23 * js::sin(shell_phase * 2.37))) * js::exp(-t / (0.018 + (size * 0.045))) * 0.2;
            } else if (mechanism == 2) {
                // Cavitation re-expansions, at the aperiodic spacings above
                transmission = (1.0 - (t / (front_time * 2.0))) * js::exp(-t / (front_time * 2.0)) * 0.9;
            } else if (mechanism == 3) {
                transmission = (mid - low) * 5.5 * js::exp(-t / (0.08 + (size * 0.2))) * (1.0 - js::exp(-t / 0.012));
            }
            add(
                out, i,
                event.gain * (
                    (pressure * ((front * type.front) + (pressure_body * type.body) + transmission)) +
                    (blast * type.gas * plume) +
                    (tail * type.body * roll)
                ) * 0.8
            );
        }
    }
    // A gas jet has an audible opening and several uneven billows
    Random       gas_random    = Sound_dsp::rng((Sound_dsp::value(p, "seed", 0.5) * 0.71) + 0.193);
    const double jet_delay     = (mechanism == 6) ? 0.015 : ((mechanism == 1) ? 0.045 : (0.07 + (size * 0.045)));
    const double jet_life      =
        (0.1 + (duration * (0.12 + (tail * 0.3)))) *
        ((mechanism == 6) ? 1.5 : ((mechanism == 2) ? 0.35 : ((mechanism == 5) ? 0.12 : 1.0)));
    const double gas_low_rate  = coefficient(50.0 + (80.0 * (1.0 - size)));
    const double gas_high_rate = coefficient((mechanism == 2) ? 170.0 : (700.0 + (4700.0 * js::pow(1.0 - size, 0.65))));
    double       jet_low       = 0.0;
    double       jet_high      = 0.0;
    double       jet_motion    = 0.0;
    for (int i = 0; i < frames; ++i) {
        const double t = (static_cast<double>(i) / rate) - jet_delay;
        const double n = (gas_random() * 2.0) - 1.0;
        jet_low    += gas_low_rate * (n - jet_low);
        jet_high   += gas_high_rate * (n - jet_high);
        jet_motion += coefficient(13.0) * ((gas_random() * 2.0) - 1.0 - jet_motion);
        if ((t >= 0.0) && (gas > 0.0)) {
            const double opening  = (1.0 - js::exp(-t / (0.02 + (size * 0.035))));
            const double envelope = opening * js::exp(-t / jet_life);
            const double billow   = 0.48 + (js::abs(jet_motion) * 9.0) + (0.25 * js::pow(js::sin(t * (11.0 + (size * 9.0))), 2.0));
            add(out, i, gas * ((mechanism == 5) ? 0.2 : 1.0) * envelope * billow * (((jet_high - jet_low) * 1.9) + (jet_low * 2.2)));
        }
        if ((mechanism == 7) && ((t + jet_delay) < events[0].time)) {
            const double u = (t + jet_delay) / events[0].time;
            add(out, i, (jet_high - jet_low) * blast * js::pow(u, 3.0) * 0.65);
        }
    }
    // Secondary fronts travel through heavy material; separate random streams
    // keep their placement stable when the gas or debris level changes
    Random       shock_random = Sound_dsp::rng((Sound_dsp::value(p, "seed", 0.5) * 0.61) + 0.317);
    const double shock_count  = 2.0 + js::round(aftershock * 4.0);
    for (int event = 0; (static_cast<double>(event) < shock_count) && (aftershock > 0.0); ++event) {
        const double index    = static_cast<double>(event);
        const double arrival  = 0.12 + (duration * (0.04 + (index * 0.115)) * (0.8 + (shock_random() * 0.4)));
        const int    start    = static_cast<int>(js::round(arrival * rate));
        const double life     = (0.025 + (size * 0.1)) * (0.7 + (shock_random() * 0.6));
        const double strength = aftershock * js::pow(0.7, index) * (0.75 + (size * 0.8)) * ((mechanism == 5) ? 0.06 : 1.0);
        double       low      = 0.0;
        double       dc       = 0.0;
        const double lp       = coefficient(55.0 + (90.0 * (1.0 - size)));
        const double end      = js::min(static_cast<double>(frames), static_cast<double>(start) + js::ceil(life * 8.0 * rate));
        for (int i = start; static_cast<double>(i) < end; ++i) {
            const double t = static_cast<double>(i - start) / rate;
            const double q = t / (0.006 + (size * 0.016));
            low += lp * ((shock_random() * 2.0) - 1.0 - low);
            dc  += coefficient(12.0) * (low - dc);
            add(out, i, strength * (((1.0 - q) * js::exp(-q) * 0.8) + ((low - dc) * 7.0 * (1.0 - js::exp(-t / 0.009)) * js::exp(-t / life))));
        }
    }
    const int pieces = static_cast<int>(js::round(debris * 48.0));
    for (int piece = 0; piece < pieces; ++piece) {
        const int    start     = static_cast<int>(
            js::floor((0.018 + (rubble_size * 0.055) + (random() * duration * (0.04 + (spread * 0.8)))) * rate)
        );
        const double chunk     = random();
        const double life      = (0.002 + (chunk * 0.025)) * (0.25 + (rubble_size * 2.5));
        const double gain      = debris * (0.1 + (random() * 0.3)) * (0.7 + rubble_size);
        const int    length    = static_cast<int>(js::min(static_cast<double>(frames - start), js::ceil(life * rate * 7.0)));
        const double damping   = js::exp(-1.0 / (life * rate));
        const double dust_rate = coefficient((1200.0 + (random() * 8500.0)) * js::pow(1.0 - (rubble_size * 0.94), 2.0));
        const double body_rate = coefficient(45.0 + (random() * 600.0 * js::pow(1.0 - (rubble_size * 0.85), 2.0)));
        double       dust      = 0.0;
        double       body      = 0.0;
        double       envelope  = 1.0;
        for (int j = 0; j < length; ++j) {
            const double noise = (random() * 2.0) - 1.0;
            dust += dust_rate * (noise - dust);
            body += body_rate * (noise - body);
            const double q = (static_cast<double>(j) / rate) / (0.0004 + (rubble_size * 0.009));
            add(
                out, start + j,
                ((dust * (1.0 - (rubble_size * 0.7))) + (body * (0.5 + (rubble_size * 5.0))) + ((1.0 - q) * js::exp(-q) * rubble_size)) * envelope * gain
            );
            envelope *= damping;
        }
    }
    if (space > 0.0) {
        // Three unequal, damped recirculating paths smear the pressure field
        constexpr std::array<double, 3>   times{0.071, 0.113, 0.173};
        std::array<std::vector<float>, 3> delays;
        for (std::size_t j = 0; j < delays.size(); ++j) {
            delays[j] = Sound_dsp::make_buffer(js::max(1.0, js::round(times[j] * (0.6 + (space * 1.8)) * rate)));
        }
        std::array<std::size_t, 3> heads{};
        std::array<double, 3>      smoothed{};
        for (int i = 0; i < frames; ++i) {
            const double input = static_cast<double>(out[static_cast<std::size_t>(i)]);
            double       echo  = 0.0;
            for (std::size_t j = 0; j < delays.size(); ++j) {
                std::vector<float>& buffer = delays[j];
                const std::size_t   head   = heads[j];
                const double        sample = static_cast<double>(buffer[head]);
                smoothed[j] += 0.08 * (sample - smoothed[j]);
                buffer[head] = js::fround((input * 0.36) + (smoothed[j] * (0.2 + (space * 0.48))));
                echo += smoothed[j];
                heads[j] = (head + 1) % buffer.size();
            }
            add(out, i, echo * space * 0.7);
        }
    }
    const double final_rate = coefficient(80.0 + (15000.0 * js::pow(1.0 - muffle, 3.0)));
    double       filtered   = 0.0;
    for (float& sample : out) {
        filtered += final_rate * (static_cast<double>(sample) - filtered);
        sample = js::fround(filtered);
    }
    return Sound_dsp::finish(std::move(out), Sound_dsp::value(p, "masterVolume", 0.5));
}

} // namespace erhe::bfxr
