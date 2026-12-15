#pragma once

#include "erhe_scene/animation.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace erhe::scene {
    class Xformable; using Node = Xformable;
}

namespace editor {

// Keyframe editing helpers shared by the Animation window and the MCP
// animation tools. All edits operate directly on Animation_sampler storage
// (timestamps + data) using the glTF layout:
//   STEP / LINEAR: one value block of component_count floats per key
//   CUBICSPLINE:   [in_tangent, value, out_tangent] blocks per key
// Channel::value_offset already points at the value element inside a key
// block (the glTF loader sets it to component_count for CUBICSPLINE), so
// value indexing is uniform across interpolation modes.

// Snapshot of one sampler's keyframe storage, used for undo/redo.
class Animation_sampler_state
{
public:
    std::size_t                              sampler_index{0};
    erhe::scene::Animation_interpolation_mode interpolation_mode{erhe::scene::Animation_interpolation_mode::LINEAR};
    std::vector<float>                       timestamps;
    std::vector<float>                       data;
};

[[nodiscard]] auto capture_sampler_state(const erhe::scene::Animation& animation, std::size_t sampler_index) -> Animation_sampler_state;
void restore_sampler_state(erhe::scene::Animation& animation, const Animation_sampler_state& state);

// Floats per key in sampler.data (0 when the sampler has no keys).
[[nodiscard]] auto get_sampler_value_stride(const erhe::scene::Animation_sampler& sampler) -> std::size_t;

// Index into sampler.data of the value of (key, component) for a channel.
[[nodiscard]] auto get_key_value_index(
    const erhe::scene::Animation& animation,
    std::size_t                   channel_index,
    std::size_t                   key_index,
    std::size_t                   component
) -> std::size_t;

[[nodiscard]] auto get_keyframe_value(
    const erhe::scene::Animation& animation,
    std::size_t                   channel_index,
    std::size_t                   key_index,
    std::size_t                   component
) -> float;

void set_keyframe_value(
    erhe::scene::Animation& animation,
    std::size_t             channel_index,
    std::size_t             key_index,
    std::size_t             component,
    float                   value
);

// Moves a keyframe in time, clamped between its neighbor keys so timestamps
// stay strictly increasing. Returns the applied (possibly clamped) time.
auto set_keyframe_time(
    erhe::scene::Animation& animation,
    std::size_t             sampler_index,
    std::size_t             key_index,
    float                   time
) -> float;

// Inserts a keyframe at the given time, evaluating every channel that uses
// the sampler so the curve shape is preserved (CUBICSPLINE tangents are
// estimated from the local derivative). If a key already exists at the time
// (within a small epsilon) no key is added. Returns the key index of the
// (new or existing) key.
auto insert_keyframe(
    erhe::scene::Animation& animation,
    std::size_t             sampler_index,
    float                   time
) -> std::size_t;

// Deletes a keyframe. Refuses to delete the last remaining key of a sampler
// (returns false).
auto delete_keyframe(
    erhe::scene::Animation& animation,
    std::size_t             sampler_index,
    std::size_t             key_index
) -> bool;

// Changes a sampler's interpolation mode, converting its data layout: to
// CUBICSPLINE each key grows to [in_tangent, value, out_tangent] with the
// tangents synthesized by recompute_sampler_tangents(); from CUBICSPLINE the
// tangents are dropped. The value_offset of every channel reading the
// sampler follows the layout. Returns false when the mode is already set.
auto set_sampler_interpolation_mode(
    erhe::scene::Animation&                   animation,
    std::size_t                               sampler_index,
    erhe::scene::Animation_interpolation_mode mode
) -> bool;

// Sets every CUBICSPLINE tangent of the sampler to the Catmull-Rom slope of
// its component curve (erhe::math::catmull_rom_slope), the smooth default.
// No-op for other interpolation modes.
void recompute_sampler_tangents(erhe::scene::Animation& animation, std::size_t sampler_index);

enum class Tangent_side : int {
    in  = 0, // arriving at the key
    out = 1  // leaving the key
};

// The in / out tangent (value units per second) of one key component of a
// CUBICSPLINE sampler; the sampler must be CUBICSPLINE.
[[nodiscard]] auto get_keyframe_tangent(
    const erhe::scene::Animation& animation,
    std::size_t                   channel_index,
    std::size_t                   key_index,
    std::size_t                   component,
    Tangent_side                  side
) -> float;

void set_keyframe_tangent(
    erhe::scene::Animation& animation,
    std::size_t             channel_index,
    std::size_t             key_index,
    std::size_t             component,
    Tangent_side            side,
    float                   tangent
);

// Resets the cached seek position of every channel; must be called after any
// edit that changes key count or ordering.
void reset_channel_seek_state(erhe::scene::Animation& animation);

// True when the (channel, component) curve actually changes over time:
// any key value differs from the first key's value, or (CUBICSPLINE with
// more than one key) any tangent is non-zero. Constant curves - common in
// glTF exports that key every node - return false.
[[nodiscard]] auto is_component_animated(
    const erhe::scene::Animation& animation,
    std::size_t                   channel_index,
    std::size_t                   component
) -> bool;

// True when any component of the channel is animated.
[[nodiscard]] auto is_channel_animated(
    const erhe::scene::Animation& animation,
    std::size_t                   channel_index
) -> bool;

// Full structural snapshot of an animation's keyframe storage (all samplers
// and channels). Used for undo of edits that change the shape of the
// samplers / channels arrays (channel creation, keying multiple samplers at
// once), which the per-sampler Animation_sampler_state cannot represent.
class Animation_state
{
public:
    std::vector<erhe::scene::Animation_sampler> samplers;
    std::vector<erhe::scene::Animation_channel> channels;
};

[[nodiscard]] auto capture_animation_state(const erhe::scene::Animation& animation) -> Animation_state;
void restore_animation_state(erhe::scene::Animation& animation, const Animation_state& state);

// Takes the matching channels out of the state, with the samplers that only they used.
void remove_channels(Animation_state& state, const std::function<bool(const erhe::scene::Animation_channel&)>& is_removed);

// Before `state` is restored over an applied animation: no later apply or clear reaches the channels it drops.
void clear_animated_values_of_dropped_channels(erhe::scene::Animation& animation, const Animation_state& state);

// The node's current local (parent-from-node) value for an animation path,
// in glTF component order: translation / scale in xyz, rotation quaternion
// in xyzw.
[[nodiscard]] auto get_node_path_value(const erhe::scene::Node& node, erhe::scene::Animation_path path) -> glm::vec4;

// Finds the channel animating (target, path); returns false when there is
// none.
[[nodiscard]] auto find_channel(
    const erhe::scene::Animation& animation,
    const erhe::scene::Node*      target,
    erhe::scene::Animation_path   path,
    std::size_t&                  out_channel_index
) -> bool;

// Returns the channel animating (target, path), creating it if needed: a
// new LINEAR sampler seeded with a single key at `time` holding the node's
// current value, plus the channel referencing it.
auto ensure_channel(
    erhe::scene::Animation&                   animation,
    const std::shared_ptr<erhe::scene::Node>& target,
    erhe::scene::Animation_path               path,
    float                                     time
) -> std::size_t;

// Writes the node's current value for the channel's path as a key at `time`
// (inserting a new key, or overwriting the values of a key already at that
// time). Returns the key index.
auto set_key_from_node(
    erhe::scene::Animation& animation,
    std::size_t             channel_index,
    float                   time
) -> std::size_t;

// Deletes the key at (approximately) `time` from the channel's sampler.
// Returns false when there is no key at that time or it is the sampler's
// last remaining key.
auto delete_key_at_time(
    erhe::scene::Animation& animation,
    std::size_t             channel_index,
    float                   time
) -> bool;

}
