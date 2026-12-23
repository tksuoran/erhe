#pragma once

#include "erhe_bfxr/random.hpp"

#include <string_view>
#include <vector>

namespace erhe::bfxr {

class Params;

enum class Buffer_ends { fade, loop };

// js/audio/SoundDSP.js
class Sound_dsp
{
public:
    static constexpr double rate = 44100.0;

    [[nodiscard]] static auto clamp(double value, double low, double high) -> double;
    [[nodiscard]] static auto rng  (double seed) -> Random;

    // The value() or v() helper most of the DSPs define: clamped, or the fallback when it is no finite number
    [[nodiscard]] static auto value(const Params& params, std::string_view name, double fallback, double low = 0.0, double high = 1.0) -> double;

    // new Float32Array(length)
    [[nodiscard]] static auto make_buffer(double length) -> std::vector<float>;

    [[nodiscard]] static auto finish(std::vector<float> buffer, double volume = 0.5, Buffer_ends ends = Buffer_ends::fade) -> std::vector<float>;
};

} // namespace erhe::bfxr
