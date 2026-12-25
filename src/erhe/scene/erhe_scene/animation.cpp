#include "erhe_scene/animation.hpp"

#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_log.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/gtc/quaternion.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <compare>
#include <functional>
#include <limits>

namespace erhe::scene {

auto get_component_count(const Animation_path path) -> std::size_t
{
    switch (path) {
        case Animation_path::TRANSLATION: return 3; // T_x, T_y, T_z
        case Animation_path::ROTATION:    return 4; // Q_x, Q_y, Q_z, Q_w
        case Animation_path::SCALE:       return 3; // S_x, S_y, S_z
        default:                          return 0;
    }
}

auto get_component_count(const erhe::property::Dependency_property& property) -> std::size_t
{
    switch (property.get_type()) {
        case erhe::property::Property_type::boolean:         return 1;
        case erhe::property::Property_type::integer:         return 1;
        case erhe::property::Property_type::floating:        return 1;
        case erhe::property::Property_type::double_floating: return 1;
        case erhe::property::Property_type::enumeration:     return 1;
        case erhe::property::Property_type::vec2:            return 2;
        case erhe::property::Property_type::ivec2:           return 2;
        case erhe::property::Property_type::vec3:            return 3;
        case erhe::property::Property_type::ivec3:           return 3;
        case erhe::property::Property_type::vec4:            return 4;
        case erhe::property::Property_type::ivec4:           return 4;
        case erhe::property::Property_type::quat:            return 4;
        default:                                             return 0;
    }
}

auto get_component_count(const Animation_channel& channel) -> std::size_t
{
    return (channel.property != nullptr) ? get_component_count(*channel.property) : 0;
}

// Runs per channel per frame: static texts only.
auto get_animation_refusal(const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> std::string_view
{
    if (get_component_count(property) == 0) {
        return "its type has no keyframe form";
    }
    const erhe::property::Property_metadata& metadata = property.get_metadata(item.get_property_owner_type());
    if (metadata.is_computed()) {
        return "it is computed";
    }
    if (property.is_read_only()) {
        return "it is read-only";
    }
    if ((metadata.flags & erhe::property::Property_flags::animatable) == 0u) {
        return "it is not declared animatable";
    }
    return {};
}

auto is_animatable(const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> bool
{
    return get_animation_refusal(item, property).empty();
}

auto is_step_valued(const erhe::property::Dependency_property& property) -> bool
{
    switch (property.get_type()) {
        case erhe::property::Property_type::boolean:
        case erhe::property::Property_type::integer:
        case erhe::property::Property_type::enumeration:
        case erhe::property::Property_type::ivec2:
        case erhe::property::Property_type::ivec3:
        case erhe::property::Property_type::ivec4:
            return true;
        default:
            return false;
    }
}

auto get_default_interpolation_mode(const erhe::property::Dependency_property& property) -> Animation_interpolation_mode
{
    return is_step_valued(property) ? Animation_interpolation_mode::STEP : Animation_interpolation_mode::LINEAR;
}

auto get_transform_property(const Animation_path path) -> const erhe::property::Dependency_property*
{
    switch (path) {
        case Animation_path::TRANSLATION: return Xformable::translation_property.get_ptr();
        case Animation_path::ROTATION:    return Xformable::rotation_property.get_ptr();
        case Animation_path::SCALE:       return Xformable::scale_property.get_ptr();
        default:                          return nullptr;
    }
}

[[nodiscard]] static auto get_property_path(const erhe::property::Dependency_property* const property) -> Animation_path
{
    if (property == nullptr) {
        return Animation_path::INVALID;
    }
    if (property == Xformable::translation_property.get_ptr()) {
        return Animation_path::TRANSLATION;
    }
    if (property == Xformable::rotation_property.get_ptr()) {
        return Animation_path::ROTATION;
    }
    if (property == Xformable::scale_property.get_ptr()) {
        return Animation_path::SCALE;
    }
    return Animation_path::INVALID;
}

auto get_animation_path(const Animation_channel& channel) -> Animation_path
{
    return get_property_path(channel.property);
}

auto get_target_node(const Animation_channel& channel) -> std::shared_ptr<Xformable>
{
    if (!erhe::is<Xformable>(channel.target)) {
        return {};
    }
    return std::static_pointer_cast<Xformable>(channel.target);
}

auto make_transform_channel(
    std::shared_ptr<Xformable> target,
    const Animation_path       path,
    const std::size_t          sampler_index,
    const std::size_t          value_offset
) -> Animation_channel
{
    return Animation_channel{
        .property       = get_transform_property(path),
        .sampler_index  = sampler_index,
        .target         = std::move(target),
        .start_position = 0,
        .value_offset   = value_offset
    };
}

auto pack_property_value(const erhe::property::Property_value& value) -> glm::vec4
{
    using namespace erhe::property;
    switch (type_of(value)) {
        case Property_type::boolean:         return glm::vec4{std::get<bool>(value) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
        case Property_type::integer:         return glm::vec4{static_cast<float>(std::get<int>(value)), 0.0f, 0.0f, 0.0f};
        case Property_type::floating:        return glm::vec4{std::get<float>(value), 0.0f, 0.0f, 0.0f};
        case Property_type::double_floating: return glm::vec4{static_cast<float>(std::get<double>(value)), 0.0f, 0.0f, 0.0f};
        case Property_type::enumeration:     return glm::vec4{static_cast<float>(std::get<Enum_value>(value).value), 0.0f, 0.0f, 0.0f};
        case Property_type::vec2:            return glm::vec4{std::get<glm::vec2>(value), 0.0f, 0.0f};
        case Property_type::vec3:            return glm::vec4{std::get<glm::vec3>(value), 0.0f};
        case Property_type::vec4:            return std::get<glm::vec4>(value);
        case Property_type::ivec2:           return glm::vec4{glm::vec2{std::get<glm::ivec2>(value)}, 0.0f, 0.0f};
        case Property_type::ivec3:           return glm::vec4{glm::vec3{std::get<glm::ivec3>(value)}, 0.0f};
        case Property_type::ivec4:           return glm::vec4{std::get<glm::ivec4>(value)};
        case Property_type::quat: {
            const glm::quat q = std::get<glm::quat>(value);
            return glm::vec4{q.x, q.y, q.z, q.w};
        }
        default: return glm::vec4{0.0f};
    }
}

// The inverse of pack_property_value(): the property value a sampled vec4 carries.
// A quaternion is normalized - a sampled spline and a normalized-integer
// accessor both come back not quite unit long.
[[nodiscard]] static auto unpack_value(
    const erhe::property::Property_type type,
    const glm::vec4                     value
) -> erhe::property::Property_value
{
    using namespace erhe::property;
    switch (type) {
        case Property_type::boolean:         return value.x != 0.0f;
        case Property_type::integer:         return static_cast<int>(value.x);
        case Property_type::floating:        return value.x;
        case Property_type::double_floating: return static_cast<double>(value.x);
        case Property_type::enumeration:     return Enum_value{static_cast<int32_t>(value.x)};
        case Property_type::vec2:            return glm::vec2{value};
        case Property_type::vec3:            return glm::vec3{value};
        case Property_type::vec4:            return value;
        case Property_type::ivec2:           return glm::ivec2{value.x, value.y};
        case Property_type::ivec3:           return glm::ivec3{value.x, value.y, value.z};
        case Property_type::ivec4:           return glm::ivec4{value.x, value.y, value.z, value.w};
        case Property_type::quat:            return glm::normalize(glm::quat{value.w, value.x, value.y, value.z});
        default:                             return zero_value(type);
    }
}

// The value that leaves the target untouched, in the packing
// Animation_sampler::evaluate() returns: the driven property's default (zero
// translation, identity rotation, unit scale, ...). Used when a sampler
// carries nothing usable for the channel, so that malformed animation data
// neither reads out of bounds nor collapses the target to a zero value.
[[nodiscard]] static auto identity_value(const Animation_channel& channel) -> glm::vec4
{
    if (channel.property == nullptr) {
        return glm::vec4{0.0f};
    }
    const erhe::property::Property_metadata& metadata =
        (channel.target != nullptr)
            ? channel.property->get_metadata(channel.target->get_property_owner_type())
            : channel.property->get_default_metadata();
    if (!metadata.default_value.has_value()) {
        return pack_property_value(erhe::property::zero_value(channel.property->get_type()));
    }
    return pack_property_value(metadata.default_value.value());
}

[[nodiscard]] auto get_key_value_count(const Animation_interpolation_mode interpolation_mode) -> std::size_t
{
    switch (interpolation_mode) {
        case Animation_interpolation_mode::STEP:        return 1; // value
        case Animation_interpolation_mode::LINEAR:      return 1; // value
        case Animation_interpolation_mode::CUBICSPLINE: return 3; // tangent in, value, tangent out
        default: return 0;
    }
}

auto c_str(const Animation_path path) -> const char*
{
    switch (path) {
        case Animation_path::INVALID:     return "Invalid";
        case Animation_path::TRANSLATION: return "Translation";
        case Animation_path::ROTATION:    return "Rotation";
        case Animation_path::SCALE:       return "Scale";
        default:                          return "";
    }
}

auto c_str(const Animation_interpolation_mode interpolation_mode) -> const char*
{
    switch (interpolation_mode) {
        case Animation_interpolation_mode::STEP:        return "Step";
        case Animation_interpolation_mode::LINEAR:      return "Linear";
        case Animation_interpolation_mode::CUBICSPLINE: return "Cubic Spline";
        default:                                        return "?";
    }
}

Animation_sampler::Animation_sampler() = default;

Animation_sampler::Animation_sampler(
    const Animation_interpolation_mode interpolation_mode
)
    : interpolation_mode{interpolation_mode}
{
}

Animation_sampler::~Animation_sampler() noexcept = default;

void Animation_sampler::set(std::vector<float>&& timestamps_in, std::vector<float>&& values_in)
{
    timestamps = std::move(timestamps_in);
    data       = std::move(values_in);
}

class Cubic_constants
{
public:
    // t is the keyframe-normalized time in [0, 1), t_d the keyframe delta in
    // seconds. glTF 2.0 appendix C scales both tangent terms by t_d:
    //
    //   p(t) = (2t^3 - 3t^2 + 1) v0 + t_d (t^3 - 2t^2 + t) b0 +
    //          (-2t^3 + 3t^2)    v1 + t_d (t^3 - t^2)      a1
    //
    // The stored tangents are per-second derivatives, so leaving t_d out only
    // happens to be correct when keyframes are exactly one second apart. At a
    // 30 fps sampling the tangent contribution comes out 30x too large.
    Cubic_constants(const float t, const float t_d)
    {
        const float t2 = t * t;
        const float t3 = t2 * t;
        s0 =  2.0f * t3 - 3.0f * t2 + 1.0f;
        s1 =  t_d * (t3 - 2.0f * t2 + t);
        s2 = -2.0f * t3 + 3.0f * t2;
        s3 =  t_d * (t3 - t2);
    }

    [[nodiscard]] auto interpolate(
        const glm::vec4 start_value,
        const glm::vec4 start_tangent_out,
        const glm::vec4 end_tangent_in,
        const glm::vec4 end_value
    ) const -> glm::vec4
    {
        return
            s0 * start_value       +
            s1 * start_tangent_out +
            s2 * end_value         +
            s3 * end_tangent_in;
    }

    [[nodiscard]] auto interpolate(
        const glm::vec3 start_value,
        const glm::vec3 start_tangent_out,
        const glm::vec3 end_tangent_in,
        const glm::vec3 end_value
    ) const -> glm::vec3
    {
        return
            s0 * start_value       +
            s1 * start_tangent_out +
            s2 * end_value         +
            s3 * end_tangent_in;
    }

    [[nodiscard]] auto interpolate(
        const glm::quat start_value,
        const glm::quat start_tangent_out,
        const glm::quat end_tangent_in,
        const glm::quat end_value
    ) const -> glm::quat
    {
        return
            s0 * start_value       +
            s1 * start_tangent_out +
            s2 * end_value         +
            s3 * end_tangent_in;
    }

    float s0; // coefficient for start value
    float s1; // coefficient for start tangent
    float s2; // coefficient for end value
    float s3; // coefficient for end tangent
};

void Animation_sampler::seek(Animation_channel& channel, const float time) const
{
    if (timestamps.empty()) {
        return;
    }

    // start_position is carried across calls and can outlive the sampler data
    // it was found in (Animation_edit rewrites sampler timestamps in place).
    if (channel.start_position >= timestamps.size()) {
        channel.start_position = timestamps.size() - 1;
    }

    if (timestamps[channel.start_position] == time) {
        return;
    }

    while (time < timestamps[channel.start_position]) {
        if (channel.start_position > 0) {
            --channel.start_position;
            continue;
        }
        return;
    }

    if (timestamps[channel.start_position] == time) {
        return;
    }

    std::size_t end = timestamps.size();
    for (;;) {
        std::size_t next = channel.start_position + 1;
        if (next == end) {
            return;
        }
        if (time >= timestamps[next]) {
            channel.start_position = next;
            continue;
        }
        break;
    }
}

auto Animation_sampler::evaluate(Animation_channel& channel, float time_current) const -> glm::vec4
{
    seek(channel, time_current);

    using namespace glm;

    // A sampler with no keyframes (or with too little data for the keyframe
    // seek() settled on) carries nothing to evaluate. Animation data comes
    // from files, so this is a malformed-input path, not an invariant: return
    // the identity value for the channel instead of indexing out of bounds.
    const std::size_t component_count = get_component_count(channel);
    const std::size_t k               = component_count * get_key_value_count(interpolation_mode);
    const std::size_t offset          = channel.start_position * k + channel.value_offset;
    if (timestamps.empty() || (component_count == 0) || (offset + component_count > data.size())) {
        return identity_value(channel);
    }

    // The channel's components as the sampler stores them, from `base`.
    const auto read = [this, component_count](const std::size_t base) -> glm::vec4 {
        glm::vec4 value{0.0f};
        for (std::size_t component = 0; component < component_count; ++component) {
            value[static_cast<glm::vec4::length_type>(component)] = data[base + component];
        }
        return value;
    };

    // Hold the keyframe value when the requested time is at or outside the
    // sampler's range, for STEP, whose "interpolation" is exactly that hold,
    // and for a property whose values have nothing in between them.
    if (
        (interpolation_mode == Animation_interpolation_mode::STEP) ||
        is_step_valued(*channel.property) ||
        (time_current < timestamps[0]) ||
        (timestamps[channel.start_position] == time_current) ||
        (timestamps.size() == channel.start_position + 1)
    ) {
        return read(offset);
    }

    // Interpolating reaches into the next keyframe, up to the end of its value
    // block: offset + k (the next keyframe's matching field) + one value. A
    // file whose output accessor is shorter than its input accessor claims can
    // reach this point, so bound it before reading.
    if (offset + k + component_count > data.size()) {
        return read(offset);
    }

    const float t_start = timestamps[channel.start_position    ];
    const float t_next  = timestamps[channel.start_position + 1];
    const float t_d     = t_next - t_start;
    // glTF requires strictly increasing timestamps. A file that violates it
    // must not take down the process: hold the start keyframe instead.
    if (!(t_d > 0.0f) || !std::isfinite(t_d)) {
        return read(offset);
    }
    // seek() leaves start_position on the keyframe at or before time_current,
    // and the holds above already took the out-of-range cases.
    ERHE_VERIFY(t_start <= time_current);
    ERHE_VERIFY(time_current < t_next);
    // Rounding gives exactly 1 when the gap is small against the key times.
    const float t = std::min((time_current - t_start) / t_d, 1.0f);
    const Cubic_constants cubic{t, t_d};

    const bool is_rotation = (channel.property->get_type() == erhe::property::Property_type::quat);
    const auto as_quat = [](const glm::vec4 value) -> glm::quat {
        return glm::quat{value.w, value.x, value.y, value.z};
    };

    if (interpolation_mode != Animation_interpolation_mode::CUBICSPLINE) {
        const glm::vec4 start_value = read(offset);
        const glm::vec4 next_value  = read(offset + k);
        if (is_rotation) {
            // Normalize the endpoints: rotation output accessors may be
            // normalized byte / short, which round-trips to a not-quite
            // unit quaternion, and slerp of non-unit inputs is not a
            // rotation.
            const glm::quat rotation_value = glm::slerp(
                glm::normalize(as_quat(start_value)),
                glm::normalize(as_quat(next_value)),
                t
            );
            return vec4{rotation_value.x, rotation_value.y, rotation_value.z, rotation_value.w};
        }
        return glm::mix(start_value, next_value, t);
    }

    const glm::vec4 start_value       = read(offset);
    const glm::vec4 start_out_tangent = read(offset + component_count);
    const glm::vec4 next_in_tangent   = read(offset + (2 * component_count));
    const glm::vec4 next_value        = read(offset + (3 * component_count));
    if (is_rotation) {
        // The cubic spline is evaluated component-wise, so the result is not
        // a unit quaternion - glTF requires normalizing it.
        const glm::quat rotation_value = glm::normalize(
            cubic.interpolate(
                as_quat(start_value),
                as_quat(start_out_tangent),
                as_quat(next_in_tangent),
                as_quat(next_value)
            )
        );
        return vec4{rotation_value.x, rotation_value.y, rotation_value.z, rotation_value.w};
    }
    return cubic.interpolate(start_value, start_out_tangent, next_in_tangent, next_value);
}

auto Animation_sampler::apply(Animation_channel& channel, const float time_current) const -> Channel_apply_result
{
    seek(channel, time_current);

    // The sampled value goes into the target's animated layer
    // (doc/erhe/property_system.md D5): the value the prim authored is the base
    // under it, so a save writes the authored state whatever the playhead
    // says and stopping the animation puts the prim back on it. The write
    // notifies the property readers but not the scene - a transform channel
    // carries only one of translation / rotation / scale, and several
    // channels can target the same prim, so Animated_layer_batch does the
    // world-transform update and the scene notification once per target.
    if (!channel.target || (channel.property == nullptr)) {
        return Channel_apply_result::no_target;
    }
    const erhe::property::Dependency_property& property = *channel.property;
    if (!is_animatable(*channel.target, property)) {
        return Channel_apply_result::refused;
    }

    const glm::vec4 value = evaluate(channel, time_current);
    channel.target->set_animated_value(property, unpack_value(property.get_type(), value));
    return Channel_apply_result::applied;
}

// Animated_layer_batch

// The node whose transform the property is a component of; null for any other property.
[[nodiscard]] static auto get_transformed_node(erhe::Item_base& item, const erhe::property::Dependency_property& property) -> Xformable*
{
    const bool is_component = get_property_path(&property) != Animation_path::INVALID;
    return (is_component && erhe::is<Xformable>(&item)) ? static_cast<Xformable*>(&item) : nullptr;
}

auto Animated_layer_batch::write(const Animation_sampler& sampler, Animation_channel& channel, const float time) -> Channel_apply_result
{
    const Channel_apply_result result = sampler.apply(channel, time);
    if (result == Channel_apply_result::applied) {
        Xformable* const node = get_transformed_node(*channel.target, *channel.property);
        if (node != nullptr) {
            m_entries.push_back(Entry{.node = node, .is_released = false});
        }
    }
    return result;
}

void Animated_layer_batch::release(erhe::Item_base& item, const erhe::property::Dependency_property& property)
{
    if (!item.has_animated_value(property)) {
        return;
    }
    Xformable* const node = get_transformed_node(item, property);
    if (node == nullptr) {
        item.clear_animated_value(property);
        return;
    }
    node->drop_animated_transform_component(property);
    m_entries.push_back(Entry{.node = node, .is_released = true});
}

void Animated_layer_batch::finish(const Descendant_update descendants)
{
    if (m_entries.empty()) {
        return;
    }
    // One entry per node, a released one first.
    std::sort(
        m_entries.begin(), m_entries.end(),
        [](const Entry& lhs, const Entry& rhs) -> bool {
            return (lhs.node != rhs.node) ? std::less<>{}(lhs.node, rhs.node) : (lhs.is_released && !rhs.is_released);
        }
    );
    m_entries.erase(
        std::unique(m_entries.begin(), m_entries.end(), [](const Entry& lhs, const Entry& rhs) -> bool { return lhs.node == rhs.node; }),
        m_entries.end()
    );

    // One serial for the whole pose: all of these nodes moved at the same time.
    // A node whose animated parent is updated after it briefly holds a world
    // transform computed from the parent's previous pose; the scene's next
    // update_node_transforms() pass walks dirty nodes ancestors-first and
    // recomputes those descendants from the final parent transform.
    const uint64_t serial = Node_transforms::get_next_serial();
    for (const Entry& entry : m_entries) {
        if (entry.is_released) {
            entry.node->handle_local_transform_written(World_transform_state::needs_update);
        } else {
            entry.node->update_world_from_node();
            entry.node->handle_transform_update(serial);
        }
    }

    if (descendants == Descendant_update::immediate) {
        // The targets of one animation may be in several scenes; a scene without dirty nodes returns at once.
        Scene* last_scene = nullptr;
        for (const Entry& entry : m_entries) {
            Scene* const scene = entry.node->get_scene();
            if ((scene != nullptr) && (scene != last_scene)) {
                scene->update_node_transforms();
                last_scene = scene;
            }
        }
    }
    m_entries.clear();
}

// Animation

Animation::Animation(const Animation&)            = default;
Animation& Animation::operator=(const Animation&) = default;
Animation::~Animation() noexcept                  = default;

namespace {

constexpr std::string_view c_animation_group = "Animation";

auto validate_playback_bound(
    const erhe::property::Dependency_object& object,
    const erhe::property::Property_value& value,
    const erhe::property::Property<float>& other_bound,
    const std::partial_ordering refused_order,
    std::string& out_error
) -> bool
{
    const float seconds = std::get<float>(value);
    if (!std::isfinite(seconds)) {
        out_error = "Enter a finite time in seconds";
        return false;
    }
    const std::optional<float> other = object.read_local_value(other_bound);
    if (other.has_value() && ((seconds <=> other.value()) == refused_order)) {
        out_error = "Start Time must be at or before End Time";
        return false;
    }
    return true;
}

} // anonymous namespace

const erhe::property::Property<float> Animation::first_time_property = erhe::property::Property<float>::register_computed(
    "first_time", Animation::property_owner_type(),
    [](const erhe::property::Dependency_object& object) -> erhe::property::Property_value { return static_cast<const Animation&>(object).get_first_time(); },
    erhe::property::Property_metadata{.flags = erhe::property::Property_flags::none, .ui = erhe::property::Property_ui{.group = c_animation_group, .tooltip = "Earliest keyframe time over the channels, in seconds", .label = "First Key Time", .visible_when = [](const erhe::property::Dependency_object& object) { return !static_cast<const Animation&>(object).channels.empty(); }}}
);
const erhe::property::Property<float> Animation::last_time_property = erhe::property::Property<float>::register_computed(
    "last_time", Animation::property_owner_type(),
    [](const erhe::property::Dependency_object& object) -> erhe::property::Property_value { return static_cast<const Animation&>(object).get_last_time(); },
    erhe::property::Property_metadata{.flags = erhe::property::Property_flags::none, .ui = erhe::property::Property_ui{.group = c_animation_group, .tooltip = "Latest keyframe time over the channels, in seconds", .label = "Last Key Time", .visible_when = [](const erhe::property::Dependency_object& object) { return !static_cast<const Animation&>(object).channels.empty(); }}}
);
const erhe::property::Property<int> Animation::sampler_count_property = erhe::property::Property<int>::register_computed(
    "sampler_count", Animation::property_owner_type(),
    [](const erhe::property::Dependency_object& object) -> erhe::property::Property_value { return static_cast<int>(static_cast<const Animation&>(object).samplers.size()); },
    erhe::property::Property_metadata{.flags = erhe::property::Property_flags::none, .ui = erhe::property::Property_ui{.group = c_animation_group, .label = "Samplers"}}
);
const erhe::property::Property<int> Animation::channel_count_property = erhe::property::Property<int>::register_computed(
    "channel_count", Animation::property_owner_type(),
    [](const erhe::property::Dependency_object& object) -> erhe::property::Property_value { return static_cast<int>(static_cast<const Animation&>(object).channels.size()); },
    erhe::property::Property_metadata{.flags = erhe::property::Property_flags::none, .ui = erhe::property::Property_ui{.group = c_animation_group, .label = "Channels"}}
);

const erhe::property::Property<float> Animation::start_time_property = erhe::property::Property<float>::register_property(
    "start_time", Animation::property_owner_type(),
    erhe::property::Property_metadata{
        .default_value = 0.0f,
        .ui = erhe::property::Property_ui{
            .group = c_animation_group, .tooltip = "Playback start in seconds", .label = "Start Time"
        },
        .bridge = erhe::property::Property_bridge{
            .validate = [](const erhe::property::Dependency_object& object, const erhe::property::Property_value& value, std::string& error) {
                return validate_playback_bound(object, value, end_time_property, std::partial_ordering::greater, error);
            }
        },
        .compute_default = [](const erhe::property::Dependency_object& object) -> erhe::property::Property_value {
            return std::min(0.0f, object.read_local_value(end_time_property).value_or(0.0f));
        }
    }
);
const erhe::property::Property<float> Animation::end_time_property = erhe::property::Property<float>::register_property(
    "end_time", Animation::property_owner_type(),
    erhe::property::Property_metadata{
        .default_value = 10.0f,
        .ui = erhe::property::Property_ui{
            .group = c_animation_group, .tooltip = "Playback end in seconds", .label = "End Time"
        },
        .bridge = erhe::property::Property_bridge{
            .validate = [](const erhe::property::Dependency_object& object, const erhe::property::Property_value& value, std::string& error) {
                return validate_playback_bound(object, value, start_time_property, std::partial_ordering::less, error);
            }
        },
        .compute_default = [](const erhe::property::Dependency_object& object) -> erhe::property::Property_value {
            return std::max(10.0f, object.read_local_value(start_time_property).value_or(10.0f));
        }
    }
);

void Animation::notify_keyframes_changed()
{
    invalidate_dependents(first_time_property.get());
    invalidate_dependents(last_time_property.get());
    invalidate_dependents(sampler_count_property.get());
    invalidate_dependents(channel_count_property.get());
}

Animation::Animation(const std::string_view name)
    : Item{name}
{
}

// A sampler with no keyframes contributes no time range (front() / back() on
// it would be undefined behavior). An animation whose samplers are all empty
// keeps the identity range these start from.
auto Animation::get_first_time() const -> float
{
    float first_time = std::numeric_limits<float>::max();
    for (auto& channel : channels) {
        const Animation_sampler& sampler = samplers.at(channel.sampler_index);
        if (sampler.timestamps.empty()) {
            continue;
        }
        first_time = std::min(first_time, sampler.timestamps.front());
    }
    return first_time;
}

auto Animation::get_last_time() const -> float
{
    float last_time = std::numeric_limits<float>::lowest();
    for (auto& channel : channels) {
        const Animation_sampler& sampler = samplers.at(channel.sampler_index);
        if (sampler.timestamps.empty()) {
            continue;
        }
        last_time = std::max(last_time, sampler.timestamps.back());
    }
    return last_time;
}

auto Animation::evaluate(const float time_current, const std::size_t channel_index, const std::size_t component) -> float
{
    auto& channel = channels.at(channel_index);
    auto& sampler = samplers.at(channel.sampler_index);
    const glm::vec4 value = sampler.evaluate(channel, time_current);
    return value[static_cast<glm::vec4::length_type>(component)];
}

void Animation::apply(const float time_current)
{
    bool has_unreported_refusal = false;
    for (Animation_channel& channel : channels) {
        // A channel can lose its target (the editor resets targets pointing
        // into a closing scene); the sampler data stays, the channel just no
        // longer applies anywhere.
        const Channel_apply_result result = m_layers.write(samplers.at(channel.sampler_index), channel, time_current);
        if (result == Channel_apply_result::refused) {
            has_unreported_refusal = has_unreported_refusal || !channel.refusal_logged;
        }
    }
    m_layers.finish(Descendant_update::deferred);
    if (has_unreported_refusal) {
        report_refused_channels();
    }
}

void Animation::report_refused_channels()
{
    std::string text;
    for (std::size_t i = 0, end = channels.size(); i < end; ++i) {
        const Animation_channel& first = channels[i];
        if (!first.target || (first.property == nullptr) || first.refusal_logged) {
            continue;
        }
        const std::string_view refusal = get_animation_refusal(*first.target, *first.property);
        if (refusal.empty()) {
            continue;
        }
        bool        is_named = false;
        std::size_t count    = 0;
        for (Animation_channel& channel : channels) {
            if (!channel.target || (channel.property != first.property) || is_animatable(*channel.target, *channel.property)) {
                continue;
            }
            is_named               = is_named || channel.refusal_logged;
            channel.refusal_logged = true;
            ++count;
        }
        if (is_named) {
            continue;
        }
        text += fmt::format(
            "{}'{}' of '{}'{} ({})",
            text.empty() ? "" : ", ",
            erhe::property::Property_registry::get().qualified_name(*first.target, *first.property),
            first.target->get_name(),
            (count > 1) ? fmt::format(" and {} more", count - 1) : std::string{},
            refusal
        );
    }
    if (!text.empty()) {
        log->warn("animation '{}' keeps channels that do not play: {}", get_name(), text);
    }
}

void Animation::clear_applied()
{
    for (const Animation_channel& channel : channels) {
        if (channel.target && (channel.property != nullptr)) {
            m_layers.release(*channel.target, *channel.property);
        }
    }
    m_layers.finish(Descendant_update::deferred);
}

} // namespace erhe::scene
