#include "operations/exclusivity_refusal.hpp"

#include "app_context.hpp"
#include "content_library/content_library.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"

#include "erhe_item/hierarchy.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"

#include <mutex>

namespace editor {

namespace {

[[nodiscard]] auto is_authoring(const App_context& context) -> bool
{
    return (context.operation_stack != nullptr) && context.operation_stack->is_recording();
}

// The channels an animation brings to nodes that are in the scene already; those of an import name nodes that are not.
[[nodiscard]] auto get_entering_animation_refusal(const erhe::Hierarchy& item, const erhe::Item_host& scene_host) -> std::string
{
    const erhe::scene::Animation* const animation = dynamic_cast<const erhe::scene::Animation*>(&item);
    if (animation != nullptr) {
        for (const erhe::scene::Animation_channel& channel : animation->channels) {
            const std::shared_ptr<erhe::scene::Node> target = erhe::scene::get_target_node(channel);
            if (!target || (target->get_item_host() != &scene_host)) {
                continue;
            }
            const bool        is_transform = (erhe::scene::get_animation_path(channel) != erhe::scene::Animation_path::INVALID);
            const std::string refusal      = get_exclusivity_refusal({}, *target, is_transform ? Exclusivity_change::add_transform_channel : Exclusivity_change::add_channel);
            if (!refusal.empty()) {
                return refusal;
            }
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item.get_children()) {
        std::string refusal = get_entering_animation_refusal(*child, scene_host);
        if (!refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

// A node that comes from another scene meets the channels that name it here.
[[nodiscard]] auto get_entering_node_refusal(const Animation_span animations, const erhe::Hierarchy& item) -> std::string
{
    const erhe::scene::Node* const node    = dynamic_cast<const erhe::scene::Node*>(&item);
    const Physics_binding          binding = (node != nullptr) ? get_physics_binding(*node) : Physics_binding::none;
    if (binding != Physics_binding::none) {
        std::string refusal = get_exclusivity_refusal(animations, item, Exclusivity_change::add_body, Exclusivity_details{.binding = binding});
        if (!refusal.empty()) {
            return refusal;
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item.get_children()) {
        std::string refusal = get_entering_node_refusal(animations, *child);
        if (!refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

} // anonymous namespace

auto get_scene_exclusivity_refusal(const erhe::Hierarchy& item, const Exclusivity_change change, const Exclusivity_details& details) -> std::string
{
    if ((change == Exclusivity_change::add_channel) || (change == Exclusivity_change::add_transform_channel)) {
        return get_exclusivity_refusal({}, item, change, details); // asks the nodes alone
    }
    const erhe::Hierarchy* const  place      = (change == Exclusivity_change::reparent) ? details.parent : &item;
    erhe::Item_host* const        scene_host = (place != nullptr) ? place->get_item_host() : nullptr;
    const Scene_root* const       scene_root = dynamic_cast<const Scene_root*>(scene_host);
    if (scene_root == nullptr) {
        return {};
    }
    const std::shared_ptr<Content_library> library = scene_root->get_content_library();
    if (!library) {
        return {};
    }
    // Copied: the questions read effective values, which may run handlers that take the library's mutex.
    std::vector<std::shared_ptr<erhe::scene::Animation>> animations;
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
        animations = library->get_all<erhe::scene::Animation>();
    }
    std::string refusal = get_exclusivity_refusal(animations, item, change, details);
    if (!refusal.empty() || (change != Exclusivity_change::reparent)) {
        return refusal;
    }
    erhe::Item_host* const item_host = item.get_item_host();
    if (item_host == scene_host) {
        return {};
    }
    refusal = get_entering_animation_refusal(item, *scene_host);
    if (refusal.empty() && (item_host != nullptr) && !animations.empty()) {
        refusal = get_entering_node_refusal(animations, item);
    }
    return refusal;
}

auto get_parent_change_refusal(const App_context& context, const erhe::Hierarchy& item, const erhe::Hierarchy* const parent) -> std::string
{
    return is_authoring(context)
        ? get_scene_exclusivity_refusal(item, Exclusivity_change::reparent, Exclusivity_details{.parent = parent})
        : std::string{};
}

auto get_new_binding_refusal(const App_context& context, const erhe::scene::Node& node, const Physics_binding binding) -> std::string
{
    if (!is_authoring(context) || (binding == Physics_binding::none) || (get_physics_binding(node) != Physics_binding::none)) {
        return {};
    }
    return get_scene_exclusivity_refusal(node, Exclusivity_change::add_body, Exclusivity_details{.binding = binding});
}

auto get_value_write_refusal(const erhe::Item_base& item, const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) -> std::string
{
    const erhe::scene::Node* const node    = dynamic_cast<const erhe::scene::Node*>(&item);
    const Physics_binding          binding = get_binding_of_property(property);
    if ((node == nullptr) || (binding == Physics_binding::none) || (value == node->get_default_value(property)) || (get_physics_binding(*node) != Physics_binding::none)) {
        return {};
    }
    return get_scene_exclusivity_refusal(*node, Exclusivity_change::add_body, Exclusivity_details{.binding = binding});
}

Physics_binding_write_guard::Physics_binding_write_guard(const App_context& context)
    : m_recording{is_authoring(context)}
{
}

auto Physics_binding_write_guard::get_refusal_of(
    const erhe::Item_base&                     item,
    const erhe::property::Dependency_property& property,
    const erhe::property::Property_value&      value
) const -> std::string
{
    return m_recording ? get_value_write_refusal(item, property, value) : std::string{};
}

void Physics_binding_write_guard::watch(const erhe::Item_base& item)
{
    const erhe::scene::Node* const node = m_recording ? dynamic_cast<const erhe::scene::Node*>(&item) : nullptr;
    if ((node != nullptr) && (get_physics_binding(*node) == Physics_binding::none)) {
        m_unbound_nodes.push_back(node);
    }
}

auto Physics_binding_write_guard::get_refusal() const -> std::string
{
    for (const erhe::scene::Node* const node : m_unbound_nodes) {
        const Physics_binding binding = get_physics_binding(*node);
        if (binding == Physics_binding::none) {
            continue;
        }
        std::string refusal = get_scene_exclusivity_refusal(*node, Exclusivity_change::add_body, Exclusivity_details{.binding = binding});
        if (!refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

} // namespace editor
