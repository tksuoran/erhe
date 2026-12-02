#include "erhe_graphics/readback_conversion.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace erhe::graphics {

auto half_to_float(const uint16_t h) -> float
{
    const uint32_t sign     = (h >> 15u) & 0x1u;
    const uint32_t exponent = (h >> 10u) & 0x1fu;
    const uint32_t mantissa = h & 0x3ffu;
    float value = 0.0f;
    if (exponent == 0u) {
        value = std::ldexp(static_cast<float>(mantissa), -24);
    } else if (exponent == 31u) {
        value = (mantissa != 0u) ? 0.0f : std::numeric_limits<float>::max(); // NaN reads as black
    } else {
        value = std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25);
    }
    return (sign != 0u) ? -value : value;
}

auto linear_to_srgb8(const float linear) -> std::byte
{
    const float c       = std::clamp(linear, 0.0f, 1.0f);
    const float encoded = (c <= 0.0031308f) ? (12.92f * c) : ((1.055f * std::pow(c, 1.0f / 2.4f)) - 0.055f);
    return static_cast<std::byte>(static_cast<uint8_t>(std::lround(encoded * 255.0f)));
}

void convert_extended_linear_rgba16f_to_srgb_rgba8(
    const std::byte*     source,
    const std::size_t    pixel_count,
    const float          sdr_white_level,
    const Readback_alpha alpha,
    std::byte*           out_rgba8
)
{
    const float sdr_white = std::max(sdr_white_level, 1.0e-3f);
    for (std::size_t i = 0; i < pixel_count; ++i) {
        uint16_t halfs[4];
        std::memcpy(&halfs[0], source + (i * 8u), sizeof(halfs));
        std::byte* const out = out_rgba8 + (i * 4u);
        for (std::size_t c = 0; c < 3; ++c) {
            out[c] = linear_to_srgb8(half_to_float(halfs[c]) / sdr_white);
        }
        out[3] = (alpha == Readback_alpha::opaque)
            ? std::byte{0xff}
            : static_cast<std::byte>(static_cast<uint8_t>(std::lround(std::clamp(half_to_float(halfs[3]), 0.0f, 1.0f) * 255.0f)));
    }
}

} // namespace erhe::graphics
