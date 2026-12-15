#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>

namespace erhe {
    class Hierarchy;
}
namespace erhe::property {
    class Dependency_property;
}
namespace erhe::scene {
    class Animation;
    class Xformable;
    using Node = Xformable;
}

namespace editor {

// The rule that a node is animated or simulated, not both (doc/editor/physics.md "Animation and physics on one node").
// operations/exclusivity_refusal.hpp asks it for the edits of a scene.

// What makes a node physics-bound.
enum class Physics_binding : unsigned int {
    none = 0,
    rigid_body,
    character,
    pickup
};

[[nodiscard]] auto get_physics_binding(const erhe::scene::Node& node) -> Physics_binding;

// What a value of the property binds: the key properties of the three value groups; none for every other property.
[[nodiscard]] auto get_binding_of_property(const erhe::property::Dependency_property& property) -> Physics_binding;

// The channels a question is about: all of a node, or those that move it and what is below it.
enum class Channel_scope : unsigned int {
    any_property = 0,
    transform
};

using Animation_span = std::span<const std::shared_ptr<erhe::scene::Animation>>;

// The first animation with a channel of the scope on the node, or nullptr.
[[nodiscard]] auto find_animation_of_node(Animation_span animations, const erhe::scene::Node& node, Channel_scope scope) -> const erhe::scene::Animation*;

// A physics-bound node and the channel it meets; animated_node is the node itself or one above it.
class Exclusivity_conflict
{
public:
    const erhe::scene::Node*      bound_node   {nullptr};
    Physics_binding               binding      {Physics_binding::none};
    const erhe::scene::Node*      animated_node{nullptr};
    const erhe::scene::Animation* animation    {nullptr};
};

// The rule itself: what `node` meets when it carries `binding`, which it may be about to get.
[[nodiscard]] auto find_exclusivity_conflict(Animation_span animations, const erhe::scene::Node& node, Physics_binding binding) -> std::optional<Exclusivity_conflict>;

enum class Exclusivity_change : unsigned int {
    add_channel = 0,       // a channel of a property that does not move the node
    add_transform_channel,
    add_body,              // the node gets Exclusivity_details::binding
    reparent               // the item and what is below it go under Exclusivity_details::parent, or enter the scene there
};

class Exclusivity_details
{
public:
    Physics_binding        binding{Physics_binding::rigid_body};
    const erhe::Hierarchy* parent {nullptr};
};

// Why the change would break the rule; empty when it does not. A reparent answers only for nodes that are not above the old place.
[[nodiscard]] auto get_exclusivity_refusal(
    Animation_span             animations,
    const erhe::Hierarchy&     item,
    Exclusivity_change         change,
    const Exclusivity_details& details = Exclusivity_details{}
) -> std::string;

// The first physics-bound node of the item and what is below it, or nullptr.
[[nodiscard]] auto find_physics_bound_node(const erhe::Hierarchy& item) -> const erhe::scene::Node*;

} // namespace editor
