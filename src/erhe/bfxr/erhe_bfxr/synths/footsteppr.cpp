#include "erhe_bfxr/synths/footsteppr.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/puredata.hpp"
#include "erhe_bfxr/puredata_parser.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace erhe::bfxr {

namespace {

constexpr std::array<std::string_view, 5> c_terrains{"snow", "grass", "dirt", "gravel", "wood"};

// step(n)(x) of js/globals.js
[[nodiscard]] auto step(const double n, const double x) -> double
{
    if ((x <= 0.0) || (x >= 1.0)) {
        return 0.0;
    }
    return ((x * x * x * n) - (x * n)) * (1.0 - x) * -1.5;
}

// The argument that resize_fn(fn, 0, 1, b1, b2)(y) of js/globals.js gives fn
[[nodiscard]] auto resize(const double y, const double b1, const double b2) -> double
{
    return (y - b1) / (b2 - b1);
}

} // anonymous namespace

// js/synths/Footsteppr.js

Footsteppr::Footsteppr()
    : Synth{"Footsteppr"}
{
    // Changes nothing in the JavaScript either
    add_generator("generate_pickup_coin", [](Random&) {});
}

// js/audio/Footsteppr_DSP.js: footstep synthesis from the PureData terrain patches
auto Footsteppr::render(Random& math_random) const -> std::vector<float>
{
    const Params&      p        = get_params();
    const double       length   = 0.1 + (0.7 * (1.0 - p.get_number("swiftness")));
    const double       heel     = p.get_number("heel");
    const double       roll     = p.get_number("roll");
    const double       ball     = p.get_number("ball");
    std::vector<float> envelope = Sound_dsp::make_buffer(length * Sound_dsp::rate);
    for (std::size_t i = 0; i < envelope.size(); ++i) {
        const double x = resize(static_cast<double>(i) / Sound_dsp::rate, 0.0, length);
        envelope[i] = js::fround(
            0.0 + // where reduce() of add_fns() starts: it makes -0 a 0
            step(heel, resize(x, 0.0, 0.3333)) +
            step(roll, resize(x, 0.125, 0.875)) +
            step(ball, resize(x, 0.6667, 1.0))
        );
    }

    const double           terrain_index = p.get_number("terrain");
    const std::string_view terrain       = js::is_element(c_terrains.size(), terrain_index)
        ? c_terrains[static_cast<std::size_t>(terrain_index)]
        : c_terrains[0];
    std::vector<float> signal = get_patch(terrain).run(envelope, math_random);
    signal = pd_mul (signal, pd_c(p.get_number("masterVolume")));
    signal = pd_clip(signal, pd_c(-1.0), pd_c(1.0));
    return pd_mul(signal, pd_c(4.0));
}

} // namespace erhe::bfxr
