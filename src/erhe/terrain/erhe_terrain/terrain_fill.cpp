#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>

namespace erhe::terrain {

namespace {

auto mix_bits(std::uint32_t value) -> std::uint32_t
{
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    value ^= value >> 16u;
    return value;
}

// An offset in [0, 256) noise units per seed and octave, so seeds pick different parts of the noise.
auto octave_offset(const std::uint32_t seed, const int octave) -> glm::vec2
{
    const std::uint32_t a = mix_bits(seed ^ mix_bits(static_cast<std::uint32_t>((2 * octave) + 1)));
    const std::uint32_t b = mix_bits(a ^ 0x9e3779b9u);
    const float         x = static_cast<float>(a >> 8u) / static_cast<float>(1u << 16u);
    const float         y = static_cast<float>(b >> 8u) / static_cast<float>(1u << 16u);
    return glm::vec2{x, y};
}

// Below, every product has a statement of its own: a compiler may fuse a product into the sum of one expression.
auto permute_289(const float x) -> float
{
    const float scaled    = x * 34.0f;
    const float y         = (scaled + 1.0f) * x;
    const float quotient  = y * (1.0f / 289.0f);
    const float multiples = std::floor(quotient) * 289.0f;
    return y - multiples;
}

auto wrap_289(const float x) -> float
{
    const float multiples = 289.0f * std::floor(x / 289.0f);
    return x - multiples;
}

}

// Scalars in the order of operations of glm::simplex: an unoptimized build calls a function per glm operator.
auto simplex_noise(const glm::vec2 position) -> float
{
    constexpr float unskew = 0.211324865405187f;  // (3 - sqrt(3)) / 6
    constexpr float skew   = 0.366025403784439f;  // (sqrt(3) - 1) / 2
    constexpr float last   = -0.577350269189626f; // 2 * unskew - 1

    const float skew_x   = position.x * skew;
    const float skew_y   = position.y * skew;
    const float s        = skew_x + skew_y;
    const float cell_x   = std::floor(position.x + s);
    const float cell_y   = std::floor(position.y + s);
    const float unskew_x = cell_x * unskew;
    const float unskew_y = cell_y * unskew;
    const float t        = unskew_x + unskew_y;
    const float x0       = (position.x - cell_x) + t;
    const float y0       = (position.y - cell_y) + t;
    const float step_x   = (x0 > y0) ? 1.0f : 0.0f;
    const float step_y   = (x0 > y0) ? 0.0f : 1.0f;

    // The three corners of the triangle: the position relative to each, and each corner's step from the cell.
    const float corner_x[3] = {x0, (x0 + unskew) - step_x, x0 + last};
    const float corner_y[3] = {y0, (y0 + unskew) - step_y, y0 + last};
    const float offset_x[3] = {0.0f, step_x, 1.0f};
    const float offset_y[3] = {0.0f, step_y, 1.0f};
    const float wrapped_x   = wrap_289(cell_x);
    const float wrapped_y   = wrap_289(cell_y);

    float terms[3];
    for (int corner = 0; corner < 3; ++corner) {
        const float x    = corner_x[corner];
        const float y    = corner_y[corner];
        const float hash = permute_289((permute_289(wrapped_y + offset_y[corner]) + wrapped_x) + offset_x[corner]);
        const float xx   = x * x;
        const float yy   = y * y;
        const float rest = 0.5f - (xx + yy);
        float       m    = (rest < 0.0f) ? 0.0f : rest;
        m = m * m;
        m = m * m;
        // Gradients: 41 points on a line, mapped onto a diamond.
        const float scaled     = hash * 0.024390243902439f; // 1 / 41
        const float doubled    = 2.0f * (scaled - std::floor(scaled));
        const float line       = doubled - 1.0f;
        const float gradient_y = std::fabs(line) - 0.5f;
        const float gradient_x = line - std::floor(line + 0.5f);
        const float gxgx       = gradient_x * gradient_x;
        const float gygy       = gradient_y * gradient_y;
        const float correction = 0.85373472095314f * (gxgx + gygy);
        const float gx         = gradient_x * x;
        const float gy         = gradient_y * y;
        m = m * (1.79284291400159f - correction);
        terms[corner] = m * (gx + gy);
    }
    return 130.0f * ((terms[0] + terms[1]) + terms[2]);
}

auto is_valid_noise_parameters(const Noise_parameters& noise) -> bool
{
    return
        (noise.octave_count >= min_noise_octave_count) &&
        (noise.octave_count <= max_noise_octave_count) &&
        (std::fabs(noise.amplitude) <= max_noise_amplitude) &&
        (noise.feature_size >= min_noise_feature_size) &&
        (noise.feature_size <= max_noise_feature_size);
}

auto sample_noise(const Noise_parameters& noise, const glm::vec2 position) -> float
{
    ERHE_VERIFY(is_valid_noise_parameters(noise));
    float sum        = 0.0f;
    float amplitude  = noise.amplitude;
    float wavelength = noise.feature_size;
    for (int octave = 0; octave < noise.octave_count; ++octave) {
        const glm::vec2 p     = (position / wavelength) + octave_offset(noise.seed, octave);
        const float     value = simplex_noise(p);
        const float     term  = amplitude * value;
        sum        = sum + term;
        amplitude  = 0.5f * amplitude;
        wavelength = 0.5f * wavelength;
    }
    return sum;
}

void fill_region(Terrain_data& terrain, const glm::ivec2 region_coordinate, const Region_fill& fill)
{
    Region* const region = terrain.find_region(region_coordinate);
    ERHE_VERIFY(region != nullptr);
    const int              size    = region->get_size();
    const std::span<float> heights = region->get_heights();
    ERHE_VERIFY(std::isfinite(fill.height));
    if (fill.kind == Fill_kind::flat) {
        std::fill(heights.begin(), heights.end(), fill.height);
        return;
    }
    ERHE_VERIFY(is_valid_noise_parameters(fill.noise));
    const float      spacing = terrain.get_sample_spacing();
    const glm::ivec2 first   = region_coordinate * size;
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            const glm::vec2 position{
                static_cast<float>(first.x + i) * spacing,
                static_cast<float>(first.y + j) * spacing
            };
            const float value = sample_noise(fill.noise, position);
            heights[(static_cast<std::size_t>(j) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(i)] = fill.height + value;
        }
    }
}

}
