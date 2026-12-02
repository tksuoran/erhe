#pragma once

#include <cstddef>
#include <cstdint>

namespace erhe::graphics {

// Pixel conversions of the swapchain screenshot readback, shared by the backends.

enum class Readback_alpha : unsigned int {
    from_source,
    opaque
};

[[nodiscard]] auto half_to_float  (uint16_t h) -> float;
[[nodiscard]] auto linear_to_srgb8(float linear) -> std::byte;

// RGBA16F extended linear sRGB, where sdr_white_level is SDR white, to sRGB
// encoded RGBA8; values above SDR white clamp.
void convert_extended_linear_rgba16f_to_srgb_rgba8(
    const std::byte* source,
    std::size_t      pixel_count,
    float            sdr_white_level,
    Readback_alpha   alpha,
    std::byte*       out_rgba8
);

} // namespace erhe::graphics
