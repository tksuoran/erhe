#include "erhe_terrain/terrain_surface.hpp"
#include "erhe_terrain/terrain_chunk.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace erhe::terrain {

auto get_ramp_factors(const glm::vec3 normal, const float height, const float snow_height) -> Ramp_factors
{
    const float slope_degrees = glm::degrees(std::acos(std::clamp(normal.y, -1.0f, 1.0f)));
    return Ramp_factors{
        .slope = glm::smoothstep(25.0f, 45.0f, slope_degrees),
        .snow  = glm::smoothstep(snow_height - 10.0f, snow_height, height)
    };
}

namespace {

auto is_valid_entry(const std::optional<std::uint8_t> entry) -> bool
{
    return !entry.has_value() || (entry.value() < surface_entry_count);
}

auto get_rule_entry(const std::optional<std::uint8_t> entry) -> std::size_t
{
    return static_cast<std::size_t>(entry.value_or(0));
}

// The entry of the largest weight other than `skip`, ties to the lower entry.
auto get_largest_entry(const Surface_weights& weights, const std::size_t skip) -> std::size_t
{
    std::size_t best = (skip == 0) ? 1 : 0;
    for (std::size_t i = best + 1; i < weights.size(); ++i) {
        if ((i != skip) && (weights[i] > weights[best])) {
            best = i;
        }
    }
    return best;
}

// lowbias32 integer mix (Chris Wellons); the dither needs no more than well spread bits.
auto mix_bits(std::uint32_t x) -> std::uint32_t
{
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

auto make_painted(const std::uint8_t entry) -> Surface_sample
{
    // A blend of 0 keeps the overlay equal to the base, so one look has one bit pattern.
    return Surface_sample{.base = entry, .overlay = entry, .blend = 0, .flags = surface_flag_painted};
}

auto layout_index(const int i, const int j, const Sample_rectangle& layout) -> std::size_t
{
    return
        (static_cast<std::size_t>(j - layout.min.y) * static_cast<std::size_t>(layout.width())) +
        static_cast<std::size_t>(i - layout.min.x);
}

const std::array<glm::ivec2, 4> c_quad_corners{glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, 1}};

}

auto get_spray_dither(const glm::ivec2 sample, const std::uint32_t sequence) -> double
{
    const std::uint32_t z    = mix_bits(static_cast<std::uint32_t>(sample.y) ^ mix_bits(sequence));
    const std::uint32_t bits = mix_bits(static_cast<std::uint32_t>(sample.x) ^ z);
    return static_cast<double>(bits >> 8u) / 16777216.0;
}

auto get_spray_units(const float units, const glm::ivec2 sample, const std::uint32_t sequence) -> int
{
    // In double the sum is exact, so integral units never round up.
    const double dithered = static_cast<double>(std::min(units, 510.0f)) + get_spray_dither(sample, sequence);
    return static_cast<int>(std::floor(dithered));
}

auto get_spray_start_sample(const Surface_weights& rule_weights) -> Surface_sample
{
    const std::size_t first  = get_largest_entry(rule_weights, surface_entry_count);
    const std::size_t second = get_largest_entry(rule_weights, first);
    const float       w1     = rule_weights[first];
    const float       w2     = rule_weights[second];
    if (!(w2 > 0.0f)) {
        return make_painted(static_cast<std::uint8_t>(first));
    }
    // w2 <= w1, so the blend is at most 128.
    const long blend = std::lround((255.0f * w2) / (w1 + w2));
    if (blend == 0) {
        return make_painted(static_cast<std::uint8_t>(first));
    }
    return Surface_sample{
        .base    = static_cast<std::uint8_t>(first),
        .overlay = static_cast<std::uint8_t>(second),
        .blend   = static_cast<std::uint8_t>(blend),
        .flags   = surface_flag_painted
    };
}

auto is_valid_surface_rule(const Surface_rule& rule) -> bool
{
    return is_valid_entry(rule.flat_entry) && is_valid_entry(rule.steep_entry) && is_valid_entry(rule.snow_entry);
}

auto get_rule_weights(const Surface_rule& rule, const Ramp_factors& ramp) -> Surface_weights
{
    Surface_weights weights{};
    const float ground = 1.0f - ramp.snow;
    weights[get_rule_entry(rule.flat_entry)]  += (1.0f - ramp.slope) * ground;
    weights[get_rule_entry(rule.steep_entry)] += ramp.slope * ground;
    weights[get_rule_entry(rule.snow_entry)]  += ramp.snow;
    return weights;
}

auto get_surface_weights(
    const Surface_sample     sample,
    const Surface_rule&      rule,
    const glm::vec3          normal,
    const float              height,
    const float              snow_height,
    const Surface_entry_mask set_entries
) -> Surface_weights
{
    if (!sample.is_painted()) {
        return get_rule_weights(rule, get_ramp_factors(normal, height, snow_height));
    }
    ERHE_VERIFY((sample.base < surface_entry_count) && (sample.overlay < surface_entry_count));
    Surface_weights weights{};
    const float overlay_share = static_cast<float>(sample.blend) / 255.0f;
    float       rule_share    = 0.0f;
    const auto add_share = [&](const std::uint8_t entry, const float share) {
        if ((set_entries & (1u << entry)) != 0) {
            weights[entry] += share;
        } else {
            rule_share += share;
        }
    };
    add_share(sample.base,    1.0f - overlay_share);
    add_share(sample.overlay, overlay_share);
    if (rule_share > 0.0f) {
        const Surface_weights rule_weights = get_rule_weights(rule, get_ramp_factors(normal, height, snow_height));
        for (std::size_t i = 0; i < weights.size(); ++i) {
            weights[i] += rule_share * rule_weights[i];
        }
    }
    return weights;
}

auto quantize_surface_weights(const Surface_weights& weights) -> Surface_weight_bytes
{
    float total = 0.0f;
    for (const float weight : weights) {
        total += std::max(weight, 0.0f);
    }
    Surface_weight_bytes bytes{};
    if (!(total > 0.0f)) {
        bytes[0] = 255;
        return bytes;
    }
    std::array<float, surface_entry_count> fractions{};
    int sum = 0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const float scaled = (std::max(weights[i], 0.0f) * 255.0f) / total;
        const float whole  = std::floor(scaled);
        bytes[i]     = static_cast<std::uint8_t>(std::min(whole, 255.0f));
        fractions[i] = scaled - whole;
        sum += bytes[i];
    }
    int remainder = 255 - sum;
    ERHE_VERIFY((remainder >= 0) && (remainder <= surface_entry_count));
    for (; remainder > 0; --remainder) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < fractions.size(); ++i) {
            if (fractions[i] > fractions[best]) {
                best = i;
            }
        }
        bytes[best] = static_cast<std::uint8_t>(bytes[best] + 1);
        fractions[best] = -1.0f;
    }
    return bytes;
}

auto get_surface_weights_at(
    const Terrain_data&      terrain,
    const Surface_rule&      rule,
    const float              snow_height,
    const Surface_entry_mask set_entries,
    const glm::vec2          position
) -> std::optional<Surface_weights>
{
    const std::optional<Quad_location> located = terrain.locate_quad(position);
    if (!located.has_value()) {
        return {};
    }
    Surface_weights result{};
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const float weight = located->weights[static_cast<glm::length_t>(corner)];
        if (weight == 0.0f) {
            continue;
        }
        const glm::ivec2      sample  = located->quad + c_quad_corners[corner];
        const Surface_weights weights = get_surface_weights(
            *terrain.find_surface_sample(sample),
            rule,
            terrain.get_sample_normal(sample),
            *terrain.find_sample(sample),
            snow_height,
            set_entries
        );
        for (std::size_t i = 0; i < result.size(); ++i) {
            result[i] += weight * weights[i];
        }
    }
    return result;
}

auto get_surface_dirty_chunk_rectangle(const Sample_rectangle& changed_samples) -> Sample_rectangle
{
    if (changed_samples.is_empty()) {
        return {};
    }
    // Chunk c holds samples 64c .. 64c + 64; weights read no neighbour.
    const glm::ivec2 first{floor_div(changed_samples.min.x - 1, chunk_quad_count), floor_div(changed_samples.min.y - 1, chunk_quad_count)};
    const glm::ivec2 last {floor_div(changed_samples.max.x - 1, chunk_quad_count), floor_div(changed_samples.max.y - 1, chunk_quad_count)};
    return Sample_rectangle::from_inclusive(first, last);
}

auto is_valid_surface_dab(const Terrain_data& terrain, const Surface_dab& dab) -> bool
{
    const bool valid_weights = std::all_of(
        dab.smudge_weights.begin(), dab.smudge_weights.end(), [](const float weight) { return std::isfinite(weight) && (weight >= 0.0f); }
    );
    return
        is_valid_dab_shape(terrain, dab.center, dab.radius, dab.strength, dab.falloff, dab.time_step) &&
        (dab.entry < surface_entry_count) &&
        is_valid_surface_rule(dab.rule) &&
        std::isfinite(dab.snow_height) &&
        is_valid_brush_shape(dab.shape) && std::isfinite(dab.center_height) &&
        valid_weights;
}

auto update_smudge_weights(const Surface_weights& carried, const Surface_weights& target, const float rate, const float time_step) -> Surface_weights
{
    const float     share = get_smudge_pickup_share(rate, time_step);
    Surface_weights result{};
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = carried[i] + ((target[i] - carried[i]) * share);
    }
    return result;
}

auto encode_surface_weights(const Surface_weights& weights, const Surface_sample previous, const double dither) -> Surface_sample
{
    const std::size_t first  = get_largest_entry(weights, surface_entry_count);
    const std::size_t second = get_largest_entry(weights, first);
    double rest = 0.0;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if ((i != first) && (i != second)) {
            rest += static_cast<double>(std::max(weights[i], 0.0f));
        }
    }
    // The other entries' share comes out of the second, as a sprayed third entry fades the lesser share out first.
    const double first_weight  = static_cast<double>(weights[first]);
    const double second_weight = static_cast<double>(weights[second]) - rest;
    if (!(second_weight > 0.0)) {
        return make_painted(static_cast<std::uint8_t>(first));
    }
    // The previous base keeps its role when it is one of the two, so an equivalent encoding never flips.
    const bool        swapped        = previous.is_painted() && (previous.base == second);
    const std::size_t base           = swapped ? second : first;
    const std::size_t overlay        = swapped ? first : second;
    const double      overlay_weight = swapped ? first_weight : second_weight;
    double            units          = (255.0 * overlay_weight) / (first_weight + second_weight);
    // A whole number of units up to rounding is that number, so the dither cannot add a unit to an unmoved blend.
    const double nearest = std::round(units);
    if (std::abs(units - nearest) < 1.0e-3) {
        units = nearest;
    }
    const double blend = std::floor(units + dither);
    if (blend <= 0.0) {
        return make_painted(static_cast<std::uint8_t>(base));
    }
    if (blend >= 255.0) {
        return make_painted(static_cast<std::uint8_t>(overlay));
    }
    return Surface_sample{
        .base    = static_cast<std::uint8_t>(base),
        .overlay = static_cast<std::uint8_t>(overlay),
        .blend   = static_cast<std::uint8_t>(blend),
        .flags   = surface_flag_painted
    };
}

auto spray_surface_sample(
    const Surface_sample sample,
    const std::uint8_t   entry,
    const int            amount,
    const Surface_sample start
) -> Surface_sample
{
    if (amount <= 0) {
        return sample;
    }
    Surface_sample result = sample.is_painted() ? sample : start;
    if (entry == result.base) {
        result.blend = static_cast<std::uint8_t>(std::max(0, static_cast<int>(result.blend) - amount));
        if (result.blend == 0) {
            result.overlay = result.base;
        }
        return result;
    }
    if (entry == result.overlay) {
        const int blend = static_cast<int>(result.blend) + amount;
        if (blend >= 255) {
            return make_painted(entry);
        }
        result.blend = static_cast<std::uint8_t>(blend);
        return result;
    }
    // A third entry: the lesser of base and overlay fades out first, then the sprayed entry fades in.
    if (result.blend > 127) {
        // The same look with the shares swapped.
        std::swap(result.base, result.overlay);
        result.blend = static_cast<std::uint8_t>(255 - result.blend);
    }
    const int share = static_cast<int>(result.blend);
    if (amount <= share) {
        result.blend = static_cast<std::uint8_t>(share - amount);
        if (result.blend == 0) {
            result.overlay = result.base;
        }
        return result;
    }
    const int rest = amount - share;
    if (rest >= 255) {
        return make_painted(entry);
    }
    result.overlay = entry;
    result.blend   = static_cast<std::uint8_t>(rest);
    return result;
}

auto apply_surface_dab(
    Terrain_data&                terrain,
    const Surface_dab&           dab,
    Surface_dab_scratch&         scratch,
    Surface_stroke_record* const record
) -> Sample_rectangle
{
    ERHE_VERIFY(is_valid_surface_dab(terrain, dab));
    const bool  smudge          = (dab.operation == Surface_operation::smudge);
    const float rate_per_second = smudge ? smudge_push_rate : dab.strength;
    const float rate_step       = rate_per_second * dab.time_step;
    const bool  takes_rate      = (dab.operation == Surface_operation::spray) || (dab.operation == Surface_operation::smooth) || smudge;
    if (takes_rate && !(rate_step > 0.0f)) {
        return {};
    }
    const float rate = std::min(1.0f, rate_step);
    const Sample_rectangle candidates = get_dab_sample_rectangle(terrain, dab.center, dab.radius);
    if (candidates.is_empty()) {
        return {};
    }
    // One sample of border for the 3 x 3 neighbourhood of smooth, two of heights for the normals of that border.
    const Sample_rectangle layout        = candidates.expand(1);
    const Sample_rectangle height_layout = candidates.expand(2);
    terrain.gather_heights(height_layout, scratch.heights, scratch.valid);
    terrain.gather_surface(layout, scratch.samples);
    scratch.results.assign(scratch.samples.begin(), scratch.samples.end());

    const float spacing = terrain.get_sample_spacing();
    const auto is_valid_sample = [&](const int i, const int j) -> bool {
        return scratch.valid[layout_index(i, j, height_layout)] != 0;
    };
    const auto sample_height = [&](const int i, const int j) -> float {
        return scratch.heights[layout_index(i, j, height_layout)];
    };
    const auto sample_normal = [&](const int i, const int j) -> glm::vec3 {
        const std::size_t x_minus = layout_index(i - 1, j, height_layout);
        const std::size_t x_plus  = layout_index(i + 1, j, height_layout);
        const std::size_t z_minus = layout_index(i, j - 1, height_layout);
        const std::size_t z_plus  = layout_index(i, j + 1, height_layout);
        return make_sample_normal(
            sample_height(i, j),
            (scratch.valid[x_minus] != 0) ? &scratch.heights[x_minus] : nullptr,
            (scratch.valid[x_plus ] != 0) ? &scratch.heights[x_plus ] : nullptr,
            (scratch.valid[z_minus] != 0) ? &scratch.heights[z_minus] : nullptr,
            (scratch.valid[z_plus ] != 0) ? &scratch.heights[z_plus ] : nullptr,
            spacing
        );
    };
    const auto sample_weights = [&](const int i, const int j, const Surface_sample sample) -> Surface_weights {
        return get_surface_weights(sample, dab.rule, sample_normal(i, j), sample_height(i, j), dab.snow_height, dab.set_entries);
    };
    if (dab.operation == Surface_operation::smooth) {
        // Read before the dab: the result does not depend on the sample order.
        scratch.weights.resize(static_cast<std::size_t>(layout.width()) * static_cast<std::size_t>(layout.height()));
        for (int j = layout.min.y; j < layout.max.y; ++j) {
            for (int i = layout.min.x; i < layout.max.x; ++i) {
                if (is_valid_sample(i, j)) {
                    const std::size_t index = layout_index(i, j, layout);
                    scratch.weights[index] = sample_weights(i, j, scratch.samples[index]);
                }
            }
        }
    }

    const float      units = dab.strength * dab.time_step * 255.0f;
    Sample_rectangle changed{};
    for (int j = candidates.min.y; j < candidates.max.y; ++j) {
        for (int i = candidates.min.x; i < candidates.max.x; ++i) {
            if (!is_valid_sample(i, j)) {
                continue;
            }
            const std::size_t index = layout_index(i, j, layout);
            const glm::vec2 position{static_cast<float>(i) * spacing, static_cast<float>(j) * spacing};
            const float     weight = get_shape_weight(dab.shape, dab.center, dab.center_height, position, sample_height(i, j), dab.radius, dab.falloff);
            const Surface_sample sample = scratch.samples[index];
            Surface_sample       result = sample;
            switch (dab.operation) {
                case Surface_operation::paint: {
                    if (weight > 0.5f) {
                        result = make_painted(dab.entry);
                    }
                    break;
                }
                case Surface_operation::unpaint: {
                    if (weight > 0.5f) {
                        result = Surface_sample{};
                    }
                    break;
                }
                case Surface_operation::spray: {
                    if (!(weight > 0.0f)) {
                        break;
                    }
                    const int      amount = get_spray_units(units * weight, glm::ivec2{i, j}, dab.sequence);
                    Surface_sample start{};
                    if (!sample.is_painted() && (amount > 0)) {
                        start = get_spray_start_sample(get_rule_weights(dab.rule, get_ramp_factors(sample_normal(i, j), sample_height(i, j), dab.snow_height)));
                    }
                    result = spray_surface_sample(sample, dab.entry, amount, start);
                    break;
                }
                case Surface_operation::smooth:
                case Surface_operation::smudge: {
                    if (!(weight > 0.0f)) {
                        break;
                    }
                    const float           share = weight * rate; // in (0, 1]
                    const Surface_weights own   = smudge ? sample_weights(i, j, sample) : scratch.weights[index];
                    Surface_weights       moved = own;
                    if (smudge) {
                        for (std::size_t e = 0; e < moved.size(); ++e) {
                            moved[e] = own[e] + ((dab.smudge_weights[e] - own[e]) * share);
                        }
                    } else {
                        // The mean as a sum of differences: equal neighbours give exactly no move.
                        Surface_weights difference{};
                        int             count = 0;
                        for (int dj = -1; dj <= 1; ++dj) {
                            for (int di = -1; di <= 1; ++di) {
                                if (!is_valid_sample(i + di, j + dj)) {
                                    continue;
                                }
                                const Surface_weights& neighbour = scratch.weights[layout_index(i + di, j + dj, layout)];
                                for (std::size_t e = 0; e < difference.size(); ++e) {
                                    difference[e] += neighbour[e] - own[e];
                                }
                                ++count;
                            }
                        }
                        for (std::size_t e = 0; e < moved.size(); ++e) {
                            moved[e] = own[e] + ((difference[e] / static_cast<float>(count)) * share);
                        }
                    }
                    if (moved != own) {
                        result = encode_surface_weights(moved, sample, get_spray_dither(glm::ivec2{i, j}, dab.sequence));
                    }
                    break;
                }
            }
            if (result != sample) {
                scratch.results[index] = result;
                changed.include(glm::ivec2{i, j});
            }
        }
    }

    if (changed.is_empty()) {
        return {};
    }
    if (record != nullptr) {
        record->capture_before(terrain, changed);
    }
    terrain.write_surface(changed, layout, std::span<const Surface_sample>{scratch.results});
    return changed;
}

}
