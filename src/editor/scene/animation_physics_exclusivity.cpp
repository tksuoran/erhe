#include "scene/animation_physics_exclusivity.hpp"

#include "game/character_properties.hpp"
#include "game/pickup_properties.hpp"
#include "scene/node_physics.hpp"

#include "erhe_item/hierarchy.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace editor {

namespace {

[[nodiscard]] auto get_binding_phrase(const Physics_binding binding) -> const char*
{
    switch (binding) {
        case Physics_binding::rigid_body: return "has a rigid body";
        case Physics_binding::character:  return "is a character";
        case Physics_binding::pickup:     return "is a pickup";
        default:                          return "is not physics-bound";
    }
}

// "'Box' has a rigid body"
[[nodiscard]] auto describe_binding(const erhe::scene::Node& node, const Physics_binding binding) -> std::string
{
    return fmt::format("'{}' {}", node.get_name(), get_binding_phrase(binding));
}

// The nodes whose channels a physics-bound node meets, nearest first, each with the channels that count there; the
// visitor returns false to end.
template <typename Visitor>
void visit_exclusive_nodes(const erhe::scene::Node& bound_node, const Visitor& visitor)
{
    Channel_scope                      scope   = Channel_scope::any_property;
    const erhe::scene::Node*           current = &bound_node;
    std::shared_ptr<erhe::scene::Node> parent;
    while (current != nullptr) {
        if (!visitor(*current, scope)) {
            return;
        }
        scope   = Channel_scope::transform;
        parent  = current->get_parent_node();
        current = parent.get();
    }
}

[[nodiscard]] auto is_in_scope(const erhe::scene::Animation_channel& channel, const Channel_scope scope) -> bool
{
    return (scope == Channel_scope::any_property) || (erhe::scene::get_animation_path(channel) != erhe::scene::Animation_path::INVALID);
}

// The animations of each channel target, each once per scope.
class Animated_targets
{
public:
    explicit Animated_targets(const Animation_span animations)
    {
        for (const std::shared_ptr<erhe::scene::Animation>& animation : animations) {
            for (const erhe::scene::Animation_channel& channel : animation->channels) {
                if (!channel.target) {
                    continue;
                }
                Target& target = m_targets[channel.target.get()];
                add(target.any_property, animation);
                if (is_in_scope(channel, Channel_scope::transform)) {
                    add(target.transform, animation);
                }
            }
        }
    }

    using Animations = std::vector<std::weak_ptr<erhe::scene::Animation>>;

    [[nodiscard]] auto is_empty() const -> bool { return m_targets.empty(); }

    [[nodiscard]] auto find(const erhe::scene::Node& node, const Channel_scope scope) const -> const Animations*
    {
        const std::unordered_map<const erhe::Item_base*, Target>::const_iterator i = m_targets.find(&node);
        if (i == m_targets.end()) {
            return nullptr;
        }
        const Animations& animations = (scope == Channel_scope::transform) ? i->second.transform : i->second.any_property;
        return animations.empty() ? nullptr : &animations;
    }

private:
    class Target
    {
    public:
        Animations any_property;
        Animations transform;
    };

    static void add(Animations& animations, const std::shared_ptr<erhe::scene::Animation>& animation)
    {
        // The channels of one animation come together, so the last entry tells.
        if (animations.empty() || (animations.back().lock() != animation)) {
            animations.push_back(animation);
        }
    }

    std::unordered_map<const erhe::Item_base*, Target> m_targets;
};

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
    for (const Physics_binding binding : c_physics_bindings) {
        if (carries_binding(node, binding)) {
            return binding;
        }
    }
    return Physics_binding::none;
}

auto carries_binding(const erhe::scene::Node& node, const Physics_binding binding) -> bool
{
    switch (binding) {
        case Physics_binding::rigid_body: return carries_node_physics(node);
        case Physics_binding::character:  return carries_character(node);
        case Physics_binding::pickup:     return carries_pickup(node);
        default:                          return false;
    }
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
                is_in_scope(channel, scope)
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
    std::optional<Exclusivity_conflict> conflict;
    visit_exclusive_nodes(
        node,
        [&](const erhe::scene::Node& animated_node, const Channel_scope scope) -> bool {
            const erhe::scene::Animation* const animation = find_animation_of_node(animations, animated_node, scope);
            if (animation != nullptr) {
                conflict = Exclusivity_conflict{.bound_node = &node, .binding = binding, .animated_node = &animated_node, .animation = animation};
            }
            return animation == nullptr;
        }
    );
    return conflict;
}

void collect_exclusivity_conflicts(const Animation_span animations, erhe::Hierarchy& root, std::vector<Node_conflict>& out_conflicts)
{
    out_conflicts.clear();
    const Animated_targets targets{animations};
    if (targets.is_empty()) {
        return;
    }
    root.for_each<erhe::scene::Node>(
        [&](erhe::scene::Node& node) -> bool {
            if (get_physics_binding(node) == Physics_binding::none) {
                return true;
            }
            Node_conflict conflict;
            visit_exclusive_nodes(
                node,
                [&](const erhe::scene::Node& animated_node, const Channel_scope scope) -> bool {
                    const Animated_targets::Animations* const found = targets.find(animated_node, scope);
                    if (found != nullptr) {
                        conflict.sources.push_back(
                            Conflict_source{
                                .node       = std::static_pointer_cast<const erhe::scene::Node>(animated_node.shared_from_this()),
                                .animations = *found
                            }
                        );
                    }
                    return true;
                }
            );
            if (!conflict.sources.empty()) {
                conflict.bound_node = std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this());
                out_conflicts.push_back(std::move(conflict));
            }
            return true;
        }
    );
}

void collect_expression_channels(const Animation_span animations, std::vector<Expression_channel>& out_channels)
{
    out_channels.clear();
    for (const std::shared_ptr<erhe::scene::Animation>& animation : animations) {
        for (const erhe::scene::Animation_channel& channel : animation->channels) {
            if (
                !channel.target || (channel.property == nullptr) ||
                !channel.target->get_expression(*channel.property).has_value() ||
                !erhe::scene::is_animatable(*channel.target, *channel.property)
            ) {
                continue;
            }
            const bool is_listed = std::any_of(
                out_channels.begin(), out_channels.end(),
                [&channel](const Expression_channel& listed) -> bool {
                    return (listed.property == channel.property) && (listed.item.lock() == channel.target);
                }
            );
            if (!is_listed) {
                out_channels.push_back(Expression_channel{.item = channel.target, .property = channel.property, .animation = animation});
            }
        }
    }
}

void describe_conflict(const Node_conflict& conflict, std::string& out_text)
{
    out_text.clear();
    const std::shared_ptr<erhe::scene::Node> bound_node = conflict.bound_node.lock();
    if (!bound_node) {
        return;
    }
    const std::back_insert_iterator<std::string> out{out_text};
    fmt::format_to(out, "'{}'", bound_node->get_name());
    const char* separator = " ";
    for (const Physics_binding binding : c_physics_bindings) {
        if (carries_binding(*bound_node, binding)) {
            fmt::format_to(out, "{}{}", separator, get_binding_phrase(binding));
            separator = " and ";
        }
    }
    for (const Conflict_source& source : conflict.sources) {
        const std::shared_ptr<const erhe::scene::Node> node = source.node.lock();
        if (!node) {
            continue;
        }
        if (node == bound_node) {
            out_text += " and is animated by";
        } else {
            fmt::format_to(out, " and is below '{}', which is moved by", node->get_name());
        }
        separator = " ";
        for (const std::weak_ptr<erhe::scene::Animation>& weak_animation : source.animations) {
            const std::shared_ptr<erhe::scene::Animation> animation = weak_animation.lock();
            if (animation) {
                fmt::format_to(out, "{}'{}'", separator, animation->get_name());
                separator = ", ";
            }
        }
    }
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
