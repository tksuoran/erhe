#include "scene/animation_physics_exclusivity.hpp"

#include "game/character_properties.hpp"
#include "game/pickup_properties.hpp"
#include "scene/node_physics.hpp"

#include "erhe_item/hierarchy.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <vector>

namespace editor {

namespace {

// "'Box' has a rigid body"
[[nodiscard]] auto describe_binding(const erhe::scene::Node& node, const Physics_binding binding) -> std::string
{
    switch (binding) {
        case Physics_binding::rigid_body: return fmt::format("'{}' has a rigid body", node.get_name());
        case Physics_binding::character:  return fmt::format("'{}' is a character", node.get_name());
        case Physics_binding::pickup:     return fmt::format("'{}' is a pickup", node.get_name());
        default:                          return fmt::format("'{}' is not physics-bound", node.get_name());
    }
}

[[nodiscard]] auto describe_unbinding(const Physics_binding binding) -> const char*
{
    switch (binding) {
        case Physics_binding::character: return "set its Character Kind to none";
        case Physics_binding::pickup:    return "turn its Pickup off";
        default:                         return "remove the body";
    }
}

[[nodiscard]] auto describe_new_binding(const erhe::scene::Node& node, const Physics_binding binding) -> std::string
{
    switch (binding) {
        case Physics_binding::character: return fmt::format("make '{}' a character", node.get_name());
        case Physics_binding::pickup:    return fmt::format("make '{}' a pickup", node.get_name());
        default:                         return fmt::format("give '{}' a rigid body", node.get_name());
    }
}

[[nodiscard]] auto get_channel_refusal(const erhe::scene::Node& node, const Exclusivity_change change) -> std::string
{
    const Physics_binding binding = get_physics_binding(node);
    if (binding != Physics_binding::none) {
        return fmt::format("{}; {} to key it", describe_binding(node, binding), describe_unbinding(binding));
    }
    const erhe::scene::Node* const below = (change == Exclusivity_change::add_transform_channel) ? find_physics_bound_node(node) : nullptr;
    if (below == nullptr) {
        return {};
    }
    const Physics_binding below_binding = get_physics_binding(*below);
    return fmt::format(
        "{} and is below '{}'; {} to key the transform of '{}'",
        describe_binding(*below, below_binding), node.get_name(), describe_unbinding(below_binding), node.get_name()
    );
}

[[nodiscard]] auto get_binding_refusal(const Animation_span animations, const erhe::scene::Node& node, const Physics_binding binding) -> std::string
{
    const std::optional<Exclusivity_conflict> conflict = find_exclusivity_conflict(animations, node, binding);
    if (!conflict.has_value()) {
        return {};
    }
    const std::string animation_name{conflict->animation->get_name()};
    if (conflict->animated_node == &node) {
        return fmt::format("'{}' is animated by '{}'; remove its channels to {}", node.get_name(), animation_name, describe_new_binding(node, binding));
    }
    return fmt::format(
        "'{}' is below '{}', which '{}' moves; remove the transform channels of '{}' to {}",
        node.get_name(), conflict->animated_node->get_name(), animation_name, conflict->animated_node->get_name(), describe_new_binding(node, binding)
    );
}

void collect_chain(const erhe::Hierarchy* const first, std::vector<const erhe::Hierarchy*>& out_chain)
{
    const erhe::Hierarchy*           current = first;
    std::shared_ptr<erhe::Hierarchy> parent;
    while (current != nullptr) {
        out_chain.push_back(current);
        parent  = current->get_parent().lock();
        current = parent.get();
    }
}

[[nodiscard]] auto get_reparent_refusal(const Animation_span animations, const erhe::Hierarchy& item, const erhe::Hierarchy* const parent) -> std::string
{
    if (animations.empty() || (parent == nullptr)) {
        return {};
    }
    const erhe::scene::Node* const bound_node = find_physics_bound_node(item);
    if (bound_node == nullptr) {
        return {};
    }
    std::vector<const erhe::Hierarchy*> old_chain;
    std::vector<const erhe::Hierarchy*> new_chain;
    collect_chain(item.get_parent().lock().get(), old_chain);
    collect_chain(parent, new_chain);
    for (const erhe::Hierarchy* const ancestor : new_chain) {
        if (std::find(old_chain.begin(), old_chain.end(), ancestor) != old_chain.end()) {
            return {}; // the rest of the chain is common to both places
        }
        const erhe::scene::Node* const       node      = dynamic_cast<const erhe::scene::Node*>(ancestor);
        const erhe::scene::Animation* const animation = (node != nullptr) ? find_animation_of_node(animations, *node, Channel_scope::transform) : nullptr;
        if (animation != nullptr) {
            return fmt::format(
                "{} and '{}' moves '{}'; '{}' cannot go below '{}'",
                describe_binding(*bound_node, get_physics_binding(*bound_node)), animation->get_name(), node->get_name(), item.get_name(), node->get_name()
            );
        }
    }
    return {};
}

} // anonymous namespace

auto get_physics_binding(const erhe::scene::Node& node) -> Physics_binding
{
    if (carries_node_physics(node)) {
        return Physics_binding::rigid_body;
    }
    if (carries_character(node)) {
        return Physics_binding::character;
    }
    return carries_pickup(node) ? Physics_binding::pickup : Physics_binding::none;
}

auto get_binding_of_property(const erhe::property::Dependency_property& property) -> Physics_binding
{
    if (&property == Node_physics::motion_mode_property.get_ptr()) {
        return Physics_binding::rigid_body;
    }
    if (&property == Character::kind_property.get_ptr()) {
        return Physics_binding::character;
    }
    return (&property == Pickup::enabled_property.get_ptr()) ? Physics_binding::pickup : Physics_binding::none;
}

auto find_animation_of_node(const Animation_span animations, const erhe::scene::Node& node, const Channel_scope scope) -> const erhe::scene::Animation*
{
    const erhe::Item_base* const target = &node;
    for (const std::shared_ptr<erhe::scene::Animation>& animation : animations) {
        for (const erhe::scene::Animation_channel& channel : animation->channels) {
            if (
                (channel.target.get() == target) &&
                ((scope == Channel_scope::any_property) || (erhe::scene::get_animation_path(channel) != erhe::scene::Animation_path::INVALID))
            ) {
                return animation.get();
            }
        }
    }
    return nullptr;
}

auto find_exclusivity_conflict(const Animation_span animations, const erhe::scene::Node& node, const Physics_binding binding) -> std::optional<Exclusivity_conflict>
{
    if (animations.empty() || (binding == Physics_binding::none)) {
        return {};
    }
    Channel_scope                      scope   = Channel_scope::any_property;
    const erhe::scene::Node*           current = &node;
    std::shared_ptr<erhe::scene::Node> parent;
    while (current != nullptr) {
        const erhe::scene::Animation* const animation = find_animation_of_node(animations, *current, scope);
        if (animation != nullptr) {
            return Exclusivity_conflict{.bound_node = &node, .binding = binding, .animated_node = current, .animation = animation};
        }
        scope   = Channel_scope::transform;
        parent  = current->get_parent_node();
        current = parent.get();
    }
    return {};
}

auto find_physics_bound_node(const erhe::Hierarchy& item) -> const erhe::scene::Node*
{
    const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
    if ((node != nullptr) && (get_physics_binding(*node) != Physics_binding::none)) {
        return node;
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item.get_children()) {
        const erhe::scene::Node* const bound_node = find_physics_bound_node(*child);
        if (bound_node != nullptr) {
            return bound_node;
        }
    }
    return nullptr;
}

auto get_exclusivity_refusal(
    const Animation_span       animations,
    const erhe::Hierarchy&     item,
    const Exclusivity_change   change,
    const Exclusivity_details& details
) -> std::string
{
    if (change == Exclusivity_change::reparent) {
        return get_reparent_refusal(animations, item, details.parent);
    }
    const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
    if (node == nullptr) {
        return {}; // a channel on a material or the scene, or a value of a prim that is no node
    }
    if (change == Exclusivity_change::add_body) {
        return get_binding_refusal(animations, *node, details.binding);
    }
    return get_channel_refusal(*node, change);
}

} // namespace editor
