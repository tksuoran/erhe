#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace erhe        { class Item_base; }
namespace erhe::scene { class Animation; }

namespace erhe::gltf {

// What an ERHE_animation channel target names that a parse does not hold (doc/gltf_extensions/ERHE_animation.md).
enum class Animation_target_kind : unsigned int {
    scene = 0, // the scene item the content enters
    path  = 1  // an item of that scene, by reference path
};

// An ERHE_animation channel whose target exists only in the scene the content enters; the caller resolves the
// target there and calls append_property_channel().
class Unresolved_animation_channel
{
public:
    std::shared_ptr<erhe::scene::Animation> animation;
    Animation_target_kind                   target_kind{Animation_target_kind::scene};
    std::string                             target_path; // Animation_target_kind::path only
    std::string                             property_name;
    std::size_t                             sampler_index{0};
};

// Appends the channel driving `property_name` of `target` with the sampler; returns the reason when the target has
// no such property, its type has no packing or the sampler's keys do not fit it. Empty: the channel was appended. A
// channel that get_animation_refusal() refuses is appended too: it does not play, and a save writes it back. The
// caller ends its appends with Animation::report_refused_channels().
[[nodiscard]] auto append_property_channel(
    erhe::scene::Animation&                 animation,
    const std::shared_ptr<erhe::Item_base>& target,
    std::string_view                        property_name,
    std::size_t                             sampler_index
) -> std::string;

} // namespace erhe::gltf
