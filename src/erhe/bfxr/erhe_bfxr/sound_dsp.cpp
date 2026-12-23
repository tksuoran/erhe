#include "erhe_bfxr/sound_dsp.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/parameter_value.hpp"

#include "erhe_verify/verify.hpp"

namespace erhe::bfxr {

auto Sound_dsp::clamp(const double value, const double low, const double high) -> double
{
    return js::max(low, js::min(high, value));
}

auto Sound_dsp::rng(const double seed) -> Random
{
    return Random::from_seed(seed);
}

auto Sound_dsp::value(const Params& params, const std::string_view name, const double fallback, const double low, const double high) -> double
{
    const double number = params.get_number(name);
    return js::is_finite(number) ? clamp(number, low, high) : fallback;
}

auto Sound_dsp::make_buffer(const double length) -> std::vector<float>
{
    if (js::is_nan(length)) {
        return {};
    }
    ERHE_VERIFY(length > -1.0);
    return std::vector<float>(static_cast<std::size_t>(js::trunc(length)), 0.0f);
}

auto Sound_dsp::finish(std::vector<float> buffer, const double volume, const Buffer_ends ends) -> std::vector<float>
{
    const double length = static_cast<double>(buffer.size());
    double       mean   = 0.0;
    for (const float value : buffer) {
        mean += js::is_finite(value) ? static_cast<double>(value) : 0.0;
    }
    mean /= js::max(1.0, length);
    const double fade_length = js::max(1.0, js::min(220.0, js::floor(length / 2.0)));
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        const double position = static_cast<double>(i);
        const double value    = js::is_finite(buffer[i]) ? (static_cast<double>(buffer[i]) - mean) : 0.0;
        const double fade     = (ends == Buffer_ends::loop) ? 1.0 : js::min(1.0, position / fade_length, (length - 1.0 - position) / fade_length);
        buffer[i] = js::fround(js::tanh(value) * clamp(volume, 0.0, 1.0) * 0.95 * fade);
    }
    return buffer;
}

} // namespace erhe::bfxr
