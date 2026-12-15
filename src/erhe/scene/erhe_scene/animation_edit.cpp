#include "erhe_scene/animation_edit.hpp"

#include "erhe_math/hermite.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace erhe::scene {

namespace {

// Minimum separation between neighboring keyframe timestamps. glTF requires
// strictly increasing timestamps; Animation_sampler::evaluate() holds the
// start keyframe rather than interpolating across a zero-length span, so a
// collapsed pair would silently freeze that segment.
constexpr float c_min_key_separation = 1.0e-4f;

[[nodiscard]] auto get_key_value_count(const Animation_interpolation_mode interpolation_mode) -> std::size_t
{
    switch (interpolation_mode) {
        case Animation_interpolation_mode::STEP:        return 1;
        case Animation_interpolation_mode::LINEAR:      return 1;
        case Animation_interpolation_mode::CUBICSPLINE: return 3;
        default:                                                     return 0;
    }
}

} // anonymous namespace

auto capture_sampler_state(const Animation& animation, const std::size_t sampler_index) -> Animation_sampler_state
{
    const Animation_sampler& sampler = animation.samplers.at(sampler_index);
    return Animation_sampler_state{
        .sampler_index      = sampler_index,
        .interpolation_mode = sampler.interpolation_mode,
        .timestamps         = sampler.timestamps,
        .data               = sampler.data
    };
}

void restore_sampler_state(Animation& animation, const Animation_sampler_state& state)
{
    Animation_sampler& sampler = animation.samplers.at(state.sampler_index);
    sampler.interpolation_mode = state.interpolation_mode;
    sampler.timestamps         = state.timestamps;
    sampler.data               = state.data;
    // The value element sits after the in-tangent block in a CUBICSPLINE key.
    const bool cubic = state.interpolation_mode == Animation_interpolation_mode::CUBICSPLINE;
    for (Animation_channel& channel : animation.channels) {
        if (channel.sampler_index == state.sampler_index) {
            channel.value_offset = cubic ? get_component_count(channel) : 0;
        }
    }
    reset_channel_seek_state(animation);
}

auto get_sampler_value_stride(const Animation_sampler& sampler) -> std::size_t
{
    if (sampler.timestamps.empty()) {
        return 0;
    }
    return sampler.data.size() / sampler.timestamps.size();
}

auto get_key_value_index(
    const Animation& animation,
    const std::size_t             channel_index,
    const std::size_t             key_index,
    const std::size_t             component
) -> std::size_t
{
    const Animation_channel& channel = animation.channels.at(channel_index);
    const Animation_sampler& sampler = animation.samplers.at(channel.sampler_index);
    const std::size_t component_count = get_component_count(channel);
    const std::size_t stride          = component_count * get_key_value_count(sampler.interpolation_mode);
    return (key_index * stride) + channel.value_offset + component;
}

auto get_keyframe_value(
    const Animation& animation,
    const std::size_t             channel_index,
    const std::size_t             key_index,
    const std::size_t             component
) -> float
{
    const Animation_channel& channel = animation.channels.at(channel_index);
    const Animation_sampler& sampler = animation.samplers.at(channel.sampler_index);
    return sampler.data.at(get_key_value_index(animation, channel_index, key_index, component));
}

void set_keyframe_value(
    Animation& animation,
    const std::size_t       channel_index,
    const std::size_t       key_index,
    const std::size_t       component,
    const float             value
)
{
    const Animation_channel& channel = animation.channels.at(channel_index);
    Animation_sampler&       sampler = animation.samplers.at(channel.sampler_index);
    sampler.data.at(get_key_value_index(animation, channel_index, key_index, component)) = value;
}

auto set_keyframe_time(
    Animation& animation,
    const std::size_t       sampler_index,
    const std::size_t       key_index,
    const float             time
) -> float
{
    Animation_sampler& sampler = animation.samplers.at(sampler_index);
    ERHE_VERIFY(key_index < sampler.timestamps.size());

    const float low = (key_index > 0)
        ? sampler.timestamps[key_index - 1] + c_min_key_separation
        : std::numeric_limits<float>::lowest();
    const float high = (key_index + 1 < sampler.timestamps.size())
        ? sampler.timestamps[key_index + 1] - c_min_key_separation
        : std::numeric_limits<float>::max();

    const float applied = (low <= high) ? std::clamp(time, low, high) : sampler.timestamps[key_index];
    sampler.timestamps[key_index] = applied;
    reset_channel_seek_state(animation);
    return applied;
}

auto insert_keyframe(
    Animation& animation,
    const std::size_t       sampler_index,
    const float             time
) -> std::size_t
{
    Animation_sampler& sampler = animation.samplers.at(sampler_index);
    ERHE_VERIFY(!sampler.timestamps.empty());

    // Existing key at (or extremely near) the requested time: no insert.
    for (std::size_t i = 0, end = sampler.timestamps.size(); i < end; ++i) {
        if (std::abs(sampler.timestamps[i] - time) < c_min_key_separation) {
            return i;
        }
    }

    const std::size_t stride = get_sampler_value_stride(sampler);
    ERHE_VERIFY(stride > 0);

    const auto        insert_pos_it = std::upper_bound(sampler.timestamps.begin(), sampler.timestamps.end(), time);
    const std::size_t insert_pos    = static_cast<std::size_t>(std::distance(sampler.timestamps.begin(), insert_pos_it));

    // Evaluate every channel that reads this sampler at the insert time
    // BEFORE mutating the storage, and build the new key block.
    std::vector<float> key_block(stride, 0.0f);
    const bool cubic = sampler.interpolation_mode == Animation_interpolation_mode::CUBICSPLINE;
    for (Animation_channel& channel : animation.channels) {
        if (channel.sampler_index != sampler_index) {
            continue;
        }
        const std::size_t component_count = get_component_count(channel);
        channel.start_position = 0;
        const glm::vec4 value = sampler.evaluate(channel, time);
        for (std::size_t c = 0; c < component_count; ++c) {
            key_block.at(channel.value_offset + c) = value[static_cast<glm::vec4::length_type>(c)];
        }
        if (cubic) {
            // Estimate tangents from the local derivative so the inserted key
            // approximately preserves the curve shape. glTF cubic spline
            // tangents are expressed in value units per second.
            const float first = sampler.timestamps.front();
            const float last  = sampler.timestamps.back();
            const float h     = std::max(c_min_key_separation, (last - first) * 1.0e-3f);
            const float t0    = std::max(first, time - h);
            const float t1    = std::min(last,  time + h);
            channel.start_position = 0;
            const glm::vec4 v0 = sampler.evaluate(channel, t0);
            channel.start_position = 0;
            const glm::vec4 v1 = sampler.evaluate(channel, t1);
            const float dt = t1 - t0;
            for (std::size_t c = 0; c < component_count; ++c) {
                const auto lc = static_cast<glm::vec4::length_type>(c);
                const float derivative = (dt > 0.0f) ? ((v1[lc] - v0[lc]) / dt) : 0.0f;
                // In-tangent block precedes the value, out-tangent follows it;
                // value_offset == component_count for CUBICSPLINE.
                key_block.at(c)                             = derivative; // in tangent
                key_block.at((2 * component_count) + c)     = derivative; // out tangent
            }
        }
    }

    sampler.timestamps.insert(sampler.timestamps.begin() + static_cast<std::ptrdiff_t>(insert_pos), time);
    sampler.data.insert(
        sampler.data.begin() + static_cast<std::ptrdiff_t>(insert_pos * stride),
        key_block.begin(),
        key_block.end()
    );
    reset_channel_seek_state(animation);
    return insert_pos;
}

auto delete_keyframe(
    Animation& animation,
    const std::size_t       sampler_index,
    const std::size_t       key_index
) -> bool
{
    Animation_sampler& sampler = animation.samplers.at(sampler_index);
    if (sampler.timestamps.size() <= 1) {
        return false;
    }
    ERHE_VERIFY(key_index < sampler.timestamps.size());
    const std::size_t stride = get_sampler_value_stride(sampler);

    sampler.timestamps.erase(sampler.timestamps.begin() + static_cast<std::ptrdiff_t>(key_index));
    sampler.data.erase(
        sampler.data.begin() + static_cast<std::ptrdiff_t>(key_index * stride),
        sampler.data.begin() + static_cast<std::ptrdiff_t>((key_index + 1) * stride)
    );
    reset_channel_seek_state(animation);
    return true;
}

auto set_sampler_interpolation_mode(
    Animation&                         animation,
    const std::size_t                               sampler_index,
    const Animation_interpolation_mode mode
) -> bool
{
    Animation_sampler& sampler = animation.samplers.at(sampler_index);
    if (sampler.interpolation_mode == mode) {
        return false;
    }
    const std::size_t key_count = sampler.timestamps.size();
    const bool        was_cubic = sampler.interpolation_mode == Animation_interpolation_mode::CUBICSPLINE;
    const bool        is_cubic  = mode == Animation_interpolation_mode::CUBICSPLINE;
    if ((was_cubic != is_cubic) && (key_count > 0)) {
        // Components per key: the value stride of the old layout divided by
        // its blocks per key.
        const std::size_t old_stride      = get_sampler_value_stride(sampler);
        const std::size_t component_count = old_stride / get_key_value_count(sampler.interpolation_mode);
        std::vector<float> converted;
        if (is_cubic) {
            converted.resize(key_count * component_count * 3, 0.0f);
            for (std::size_t key = 0; key < key_count; ++key) {
                for (std::size_t c = 0; c < component_count; ++c) {
                    converted[(key * component_count * 3) + component_count + c] = sampler.data[(key * component_count) + c];
                }
            }
        } else {
            converted.resize(key_count * component_count, 0.0f);
            for (std::size_t key = 0; key < key_count; ++key) {
                for (std::size_t c = 0; c < component_count; ++c) {
                    converted[(key * component_count) + c] = sampler.data[(key * component_count * 3) + component_count + c];
                }
            }
        }
        sampler.data = std::move(converted);
        for (Animation_channel& channel : animation.channels) {
            if (channel.sampler_index == sampler_index) {
                channel.value_offset = is_cubic ? get_component_count(channel) : 0;
            }
        }
    }
    sampler.interpolation_mode = mode;
    if (is_cubic && !was_cubic) {
        recompute_sampler_tangents(animation, sampler_index);
    }
    reset_channel_seek_state(animation);
    return true;
}

void recompute_sampler_tangents(Animation& animation, const std::size_t sampler_index)
{
    Animation_sampler& sampler = animation.samplers.at(sampler_index);
    if (sampler.interpolation_mode != Animation_interpolation_mode::CUBICSPLINE) {
        return;
    }
    const std::size_t key_count = sampler.timestamps.size();
    const std::size_t stride    = get_sampler_value_stride(sampler);
    if ((key_count == 0) || (stride == 0)) {
        return;
    }
    const std::size_t component_count = stride / 3;
    // Scratch: one component curve at a time
    static thread_local std::vector<float> values;
    values.resize(key_count);
    for (std::size_t c = 0; c < component_count; ++c) {
        for (std::size_t key = 0; key < key_count; ++key) {
            values[key] = sampler.data[(key * stride) + component_count + c];
        }
        for (std::size_t key = 0; key < key_count; ++key) {
            const float slope = erhe::math::catmull_rom_slope(sampler.timestamps, values, key, c_min_key_separation);
            sampler.data[(key * stride) + c]                           = slope; // in
            sampler.data[(key * stride) + (2 * component_count) + c]   = slope; // out
        }
    }
    reset_channel_seek_state(animation);
}

namespace {

[[nodiscard]] auto get_key_tangent_index(
    const Animation& animation,
    const std::size_t             channel_index,
    const std::size_t             key_index,
    const std::size_t             component,
    const Tangent_side            side
) -> std::size_t
{
    const Animation_channel& channel = animation.channels.at(channel_index);
    const Animation_sampler& sampler = animation.samplers.at(channel.sampler_index);
    ERHE_VERIFY(sampler.interpolation_mode == Animation_interpolation_mode::CUBICSPLINE);
    const std::size_t component_count = get_component_count(channel);
    const std::size_t stride          = component_count * 3;
    const std::size_t block           = (side == Tangent_side::in) ? 0 : (2 * component_count);
    return (key_index * stride) + block + component;
}

} // anonymous namespace

auto get_keyframe_tangent(
    const Animation& animation,
    const std::size_t             channel_index,
    const std::size_t             key_index,
    const std::size_t             component,
    const Tangent_side            side
) -> float
{
    const Animation_channel& channel = animation.channels.at(channel_index);
    const Animation_sampler& sampler = animation.samplers.at(channel.sampler_index);
    return sampler.data.at(get_key_tangent_index(animation, channel_index, key_index, component, side));
}

void set_keyframe_tangent(
    Animation& animation,
    const std::size_t       channel_index,
    const std::size_t       key_index,
    const std::size_t       component,
    const Tangent_side      side,
    const float             tangent
)
{
    const Animation_channel& channel = animation.channels.at(channel_index);
    Animation_sampler&       sampler = animation.samplers.at(channel.sampler_index);
    sampler.data.at(get_key_tangent_index(animation, channel_index, key_index, component, side)) = tangent;
}

void reset_channel_seek_state(Animation& animation)
{
    // Every keyframe edit above ends here: the computed time range and
    // counts push to their expression readers (D26).
    animation.notify_keyframes_changed();
    for (Animation_channel& channel : animation.channels) {
        channel.start_position = 0;
    }
}

auto is_component_animated(
    const Animation& animation,
    const std::size_t             channel_index,
    const std::size_t             component
) -> bool
{
    constexpr float epsilon = 1.0e-6f;

    const Animation_channel& channel = animation.channels.at(channel_index);
    const Animation_sampler& sampler = animation.samplers.at(channel.sampler_index);
    const std::size_t key_count = sampler.timestamps.size();
    if (key_count == 0) {
        return false;
    }

    const float first_value = get_keyframe_value(animation, channel_index, 0, component);
    for (std::size_t key = 1; key < key_count; ++key) {
        if (std::abs(get_keyframe_value(animation, channel_index, key, component) - first_value) > epsilon) {
            return true;
        }
    }

    // Equal key values can still wiggle between keys through non-zero
    // CUBICSPLINE tangents (a single-key sampler always evaluates to the key
    // value, so tangents only matter with at least one segment).
    if ((key_count >= 2) && (sampler.interpolation_mode == Animation_interpolation_mode::CUBICSPLINE)) {
        const std::size_t component_count = get_component_count(channel);
        const std::size_t stride          = component_count * get_key_value_count(sampler.interpolation_mode);
        for (std::size_t key = 0; key < key_count; ++key) {
            const float in_tangent  = sampler.data.at((key * stride) + component);
            const float out_tangent = sampler.data.at((key * stride) + (2 * component_count) + component);
            if ((std::abs(in_tangent) > epsilon) || (std::abs(out_tangent) > epsilon)) {
                return true;
            }
        }
    }

    return false;
}

auto is_channel_animated(
    const Animation& animation,
    const std::size_t             channel_index
) -> bool
{
    const Animation_channel& channel = animation.channels.at(channel_index);
    const std::size_t component_count = get_component_count(channel);
    for (std::size_t component = 0; component < component_count; ++component) {
        if (is_component_animated(animation, channel_index, component)) {
            return true;
        }
    }
    return false;
}

auto capture_animation_state(const Animation& animation) -> Animation_state
{
    return Animation_state{
        .samplers = animation.samplers,
        .channels = animation.channels
    };
}

void restore_animation_state(Animation& animation, const Animation_state& state)
{
    animation.samplers = state.samplers;
    animation.channels = state.channels;
    reset_channel_seek_state(animation);
}

void remove_channels(Animation_state& state, const std::function<bool(const Animation_channel&)>& is_removed)
{
    std::vector<bool> used_by_removed(state.samplers.size(), false);
    std::vector<bool> used_by_kept   (state.samplers.size(), false);
    std::vector<Animation_channel> kept;
    for (const Animation_channel& channel : state.channels) {
        if (is_removed(channel)) {
            used_by_removed.at(channel.sampler_index) = true;
        } else {
            used_by_kept.at(channel.sampler_index) = true;
            kept.push_back(channel);
        }
    }
    std::vector<Animation_sampler> samplers;
    std::vector<std::size_t>                    new_index(state.samplers.size(), 0);
    for (std::size_t i = 0, end = state.samplers.size(); i < end; ++i) {
        new_index[i] = samplers.size();
        if (used_by_kept[i] || !used_by_removed[i]) {
            samplers.push_back(state.samplers[i]);
        }
    }
    for (Animation_channel& channel : kept) {
        channel.sampler_index = new_index[channel.sampler_index];
    }
    state.samplers = std::move(samplers);
    state.channels = std::move(kept);
}

void clear_animated_values_of_dropped_channels(Animation& animation, const Animation_state& state)
{
    for (const Animation_channel& channel : animation.channels) {
        const bool is_kept = std::any_of(
            state.channels.begin(), state.channels.end(),
            [&channel](const Animation_channel& kept) -> bool {
                return (kept.target == channel.target) && (kept.property == channel.property);
            }
        );
        if (is_kept || !channel.target || (channel.property == nullptr)) {
            continue;
        }
        const std::shared_ptr<Node> node = get_target_node(channel);
        if (node && (get_animation_path(channel) != Animation_path::INVALID)) {
            node->clear_animated_local_transform(); // the three components together; the next apply writes the kept ones
        } else {
            channel.target->clear_animated_value(*channel.property);
        }
    }
}

auto get_node_path_value(const Node& node, const Animation_path path) -> glm::vec4
{
    const Trs_transform& transform = node.node_data.transforms.parent_from_node;
    switch (path) {
        case Animation_path::TRANSLATION: {
            return glm::vec4{transform.get_translation(), 0.0f};
        }
        case Animation_path::ROTATION: {
            const glm::quat rotation = transform.get_rotation();
            return glm::vec4{rotation.x, rotation.y, rotation.z, rotation.w};
        }
        case Animation_path::SCALE: {
            return glm::vec4{transform.get_scale(), 0.0f};
        }
        default: {
            return glm::vec4{0.0f};
        }
    }
}

namespace {

[[nodiscard]] auto get_property_path(const erhe::property::Dependency_property& property) -> Animation_path
{
    if (&property == Xformable::translation_property.get_ptr()) { return Animation_path::TRANSLATION; }
    if (&property == Xformable::rotation_property   .get_ptr()) { return Animation_path::ROTATION;    }
    if (&property == Xformable::scale_property      .get_ptr()) { return Animation_path::SCALE;       }
    return Animation_path::INVALID;
}

// The target's current value of the property packed as a sampler key. A
// transform component reads the node's local transform, as the player writes it.
[[nodiscard]] auto get_current_value(const erhe::Item_base& target, const erhe::property::Dependency_property& property) -> glm::vec4
{
    const Animation_path path = get_property_path(property);
    if (path != Animation_path::INVALID) {
        return get_node_path_value(static_cast<const Xformable&>(target), path);
    }
    return pack_property_value(target.get_value(property));
}

} // anonymous namespace

auto find_channel(
    const Animation&                           animation,
    const erhe::Item_base* const               target,
    const erhe::property::Dependency_property* property,
    std::size_t&                               out_channel_index
) -> bool
{
    for (std::size_t channel_index = 0; channel_index < animation.channels.size(); ++channel_index) {
        const Animation_channel& channel = animation.channels[channel_index];
        if ((channel.target.get() == target) && (channel.property == property)) {
            out_channel_index = channel_index;
            return true;
        }
    }
    return false;
}

auto ensure_channel(
    Animation&                                 animation,
    const std::shared_ptr<erhe::Item_base>&    target,
    const erhe::property::Dependency_property& property,
    const float                                time
) -> std::size_t
{
    std::size_t channel_index = 0;
    if (find_channel(animation, target.get(), &property, channel_index)) {
        return channel_index;
    }

    const std::size_t component_count = get_component_count(property);
    ERHE_VERIFY(is_animatable(*target, property));
    const glm::vec4 value = get_current_value(*target.get(), property);

    Animation_sampler sampler{get_default_interpolation_mode(property)};
    sampler.timestamps.push_back(time);
    for (std::size_t component = 0; component < component_count; ++component) {
        sampler.data.push_back(value[static_cast<glm::vec4::length_type>(component)]);
    }
    animation.samplers.push_back(std::move(sampler));

    animation.channels.push_back(
        Animation_channel{
            .property       = &property,
            .sampler_index  = animation.samplers.size() - 1,
            .target         = target,
            .start_position = 0,
            .value_offset   = 0
        }
    );
    animation.notify_keyframes_changed();
    return animation.channels.size() - 1;
}

auto set_key_from_target(
    Animation&        animation,
    const std::size_t channel_index,
    const float       time
) -> std::size_t
{
    const Animation_channel& channel = animation.channels.at(channel_index);
    ERHE_VERIFY(channel.target);
    ERHE_VERIFY(channel.property != nullptr);
    const std::size_t component_count = get_component_count(channel);
    const glm::vec4   value           = get_current_value(*channel.target, *channel.property);

    // insert_keyframe() seeds the new key with the curve's evaluated value
    // (and estimated tangents for CUBICSPLINE); the value components are then
    // overwritten with the target's current state.
    const std::size_t key_index = insert_keyframe(animation, channel.sampler_index, time);
    for (std::size_t component = 0; component < component_count; ++component) {
        set_keyframe_value(animation, channel_index, key_index, component, value[static_cast<glm::vec4::length_type>(component)]);
    }
    return key_index;
}

auto find_key_at_time(
    const Animation&  animation,
    const std::size_t channel_index,
    const float       time
) -> std::optional<std::size_t>
{
    constexpr float epsilon = 1.0e-3f;

    const Animation_channel& channel = animation.channels.at(channel_index);
    const Animation_sampler& sampler = animation.samplers.at(channel.sampler_index);

    float       best_distance = epsilon;
    std::size_t best_key      = sampler.timestamps.size();
    for (std::size_t key = 0; key < sampler.timestamps.size(); ++key) {
        const float distance = std::abs(sampler.timestamps[key] - time);
        if (distance <= best_distance) {
            best_distance = distance;
            best_key      = key;
        }
    }
    return (best_key == sampler.timestamps.size()) ? std::optional<std::size_t>{} : std::optional<std::size_t>{best_key};
}

auto delete_key_at_time(
    Animation& animation,
    const std::size_t       channel_index,
    const float             time
) -> bool
{
    const std::optional<std::size_t> key = find_key_at_time(animation, channel_index, time);
    return key.has_value() && delete_keyframe(animation, animation.channels.at(channel_index).sampler_index, key.value());
}

} // namespace erhe::scene
