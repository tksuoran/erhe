#include "erhe_terrain/terrain_color.hpp"
#include "erhe_terrain/terrain_surface.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace erhe::terrain {

namespace {

auto layout_index(const int i, const int j, const Sample_rectangle& layout) -> std::size_t
{
    return
        (static_cast<std::size_t>(j - layout.min.y) * static_cast<std::size_t>(layout.width())) +
        static_cast<std::size_t>(i - layout.min.x);
}

}

auto is_valid_color_operation(const Color_operation operation) -> bool
{
    return (operation == Color_operation::tint) || (operation == Color_operation::wet) || (operation == Color_operation::dry);
}

auto c_str(const Color_operation operation) -> const char*
{
    switch (operation) {
        case Color_operation::tint: return "tint";
        case Color_operation::wet:  return "wet";
        case Color_operation::dry:  return "dry";
        default:                    return "?";
    }
}

auto is_valid_color_dab(const Terrain_data& terrain, const Color_dab& dab) -> bool
{
    return
        is_valid_dab_shape(terrain, dab.center, dab.radius, dab.strength, dab.falloff, dab.time_step) &&
        is_valid_color_operation(dab.operation) &&
        is_valid_brush_shape(dab.shape) && std::isfinite(dab.center_height);
}

auto move_tint(const glm::u8vec3 tint, const glm::u8vec3 target, const double units, const double dither) -> glm::u8vec3
{
    int distance = 0;
    for (glm::length_t c = 0; c < 3; ++c) {
        distance = std::max(distance, std::abs(static_cast<int>(target[c]) - static_cast<int>(tint[c])));
    }
    if (distance == 0) {
        return tint;
    }
    if (units >= static_cast<double>(distance)) {
        return target;
    }
    // The farthest channel steps as spray does; the others take the nearest point of the line at that step.
    const int step = static_cast<int>(std::floor(units + dither));
    if (step == 0) {
        return tint;
    }
    glm::u8vec3 result{tint};
    for (glm::length_t c = 0; c < 3; ++c) {
        const int delta = static_cast<int>(target[c]) - static_cast<int>(tint[c]);
        if (delta == 0) {
            continue;
        }
        const int span         = std::abs(delta);
        const int channel_step = (span == distance) ? step : static_cast<int>(((2 * span * step) + distance) / (2 * distance));
        result[c] = static_cast<std::uint8_t>(static_cast<int>(tint[c]) + ((delta > 0) ? channel_step : -channel_step));
    }
    return result;
}

auto apply_color_dab(
    Terrain_data&              terrain,
    const Color_dab&           dab,
    Color_dab_scratch&         scratch,
    Color_stroke_record* const record
) -> Sample_rectangle
{
    ERHE_VERIFY(is_valid_color_dab(terrain, dab));
    const float rate_step = dab.strength * dab.time_step;
    if (!(rate_step > 0.0f)) {
        return {};
    }
    const Sample_rectangle candidates = get_dab_sample_rectangle(terrain, dab.center, dab.radius);
    if (candidates.is_empty()) {
        return {};
    }
    terrain.gather_heights(candidates, scratch.heights, scratch.valid);
    terrain.gather_color(candidates, scratch.samples);

    const float      spacing = terrain.get_sample_spacing();
    const double     units   = static_cast<double>(rate_step) * 255.0;
    Sample_rectangle changed{};
    for (int j = candidates.min.y; j < candidates.max.y; ++j) {
        for (int i = candidates.min.x; i < candidates.max.x; ++i) {
            const std::size_t index = layout_index(i, j, candidates);
            if (scratch.valid[index] == 0) {
                continue;
            }
            const glm::vec2 position{static_cast<float>(i) * spacing, static_cast<float>(j) * spacing};
            const float     weight = get_shape_weight(dab.shape, dab.center, dab.center_height, position, scratch.heights[index], dab.radius, dab.falloff);
            if (!(weight > 0.0f)) {
                continue;
            }
            const glm::ivec2   sample_coordinate{i, j};
            const double       weighted_units = units * static_cast<double>(weight);
            const Color_sample sample         = scratch.samples[index];
            Color_sample       result         = sample;
            switch (dab.operation) {
                case Color_operation::tint: {
                    result.tint = move_tint(sample.tint, dab.color, weighted_units, get_spray_dither(sample_coordinate, dab.sequence));
                    break;
                }
                case Color_operation::wet: {
                    const int amount = get_spray_units(static_cast<float>(weighted_units), sample_coordinate, dab.sequence);
                    result.wetness = static_cast<std::uint8_t>(std::min(255, static_cast<int>(sample.wetness) + amount));
                    break;
                }
                case Color_operation::dry: {
                    const int amount = get_spray_units(static_cast<float>(weighted_units), sample_coordinate, dab.sequence);
                    result.wetness = static_cast<std::uint8_t>(std::max(0, static_cast<int>(sample.wetness) - amount));
                    break;
                }
            }
            if (result != sample) {
                scratch.samples[index] = result;
                changed.include(sample_coordinate);
            }
        }
    }
    if (changed.is_empty()) {
        return {};
    }
    if (record != nullptr) {
        record->capture_before(terrain, changed);
    }
    terrain.write_color(changed, candidates, std::span<const Color_sample>{scratch.samples});
    return changed;
}

}
