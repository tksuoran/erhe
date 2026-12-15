#include "operations/exclusivity_resolution.hpp"

#include "erhe_scene/animation_edit.hpp"
#include "game/character_properties.hpp"
#include "game/pickup_properties.hpp"
#include "operations/animation_edit_operation.hpp"
#include "operations/compound_operation.hpp"
#include "operations/property_set_operation.hpp"
#include "prefabs/instance_structure.hpp"
#include "scene/node_physics.hpp"

#include "erhe_file/file.hpp"
#include "erhe_item/composition_arc.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace editor {

namespace {

// The key property of a binding and the value that takes it off.
class Binding_property
{
public:
    const erhe::property::Dependency_property& property;
    erhe::property::Property_value             off;
};

[[nodiscard]] auto get_binding_property(const Physics_binding binding) -> Binding_property
{
    switch (binding) {
        case Physics_binding::rigid_body: return {Node_physics::motion_mode_property.get(), erhe::property::make_value(erhe::physics::Motion_mode::e_none)};
        case Physics_binding::character:  return {Character::kind_property.get(),           erhe::property::make_value(Character_kind::none)};
        case Physics_binding::pickup:     return {Pickup::enabled_property.get(),           erhe::property::make_value(false)};
        default:                          ERHE_FATAL("no binding");
    }
}

[[nodiscard]] auto is_conflict_channel(const Node_conflict& conflict, const erhe::scene::Node& bound_node, const erhe::scene::Animation_channel& channel) -> bool
{
    for (const Conflict_source& source : conflict.sources) {
        const std::shared_ptr<const erhe::scene::Node> node = source.node.lock();
        if (node && (channel.target == node)) {
            return (node.get() == &bound_node) || (erhe::scene::get_animation_path(channel) != erhe::scene::Animation_path::INVALID);
        }
    }
    return false;
}

// Each animation of the conflict once.
[[nodiscard]] auto get_animations(const Node_conflict& conflict) -> std::vector<std::shared_ptr<erhe::scene::Animation>>
{
    std::vector<std::shared_ptr<erhe::scene::Animation>> animations;
    for (const Conflict_source& source : conflict.sources) {
        for (const std::weak_ptr<erhe::scene::Animation>& weak_animation : source.animations) {
            std::shared_ptr<erhe::scene::Animation> animation = weak_animation.lock();
            if (animation && (std::find(animations.begin(), animations.end(), animation) == animations.end())) {
                animations.push_back(std::move(animation));
            }
        }
    }
    return animations;
}

[[nodiscard]] auto make_entry(std::vector<std::shared_ptr<Operation>>&& operations, std::string&& description) -> std::shared_ptr<Operation>
{
    if (operations.empty()) {
        return {};
    }
    const std::shared_ptr<Compound_operation> entry = std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations)});
    entry->set_description(fmt::format("[{}] {}", entry->get_serial(), description));
    return entry;
}

} // anonymous namespace

auto get_binding_edit_refusal(const erhe::scene::Node& node) -> std::string
{
    const std::optional<std::string> read_only = read_only_part_refusal(node);
    if (read_only.has_value()) {
        return read_only.value();
    }
    if (!node.is_sealed()) {
        return {};
    }
    const Instance_position position = find_instance_position(node);
    if ((position.carrier != nullptr) && is_sealed_prefab_instance(*position.arc)) {
        return fmt::format(
            "'{}' is a part of the prefab instance '{}'; edit its file '{}'",
            node.get_name(), position.carrier->get_name(), erhe::file::to_string(position.arc->source_path)
        );
    }
    return fmt::format("'{}' is locked; turn its Edit lock off", node.get_name());
}

auto make_unbinding_operation(const std::shared_ptr<erhe::scene::Node>& node, const Physics_binding binding) -> std::shared_ptr<Operation>
{
    const Binding_property key = get_binding_property(binding);
    // In a reference instance a cleared value would uncover the template's.
    const std::optional<erhe::property::Local_state> after = node->get_reference()
        ? std::optional<erhe::property::Local_state>{key.off}
        : std::optional<erhe::property::Local_state>{};
    return std::make_shared<Property_set_operation>(node, key.property, node->read_local_state(key.property), after);
}

auto get_resolution_refusal(const Node_conflict& conflict, const Conflict_resolution resolution) -> std::string
{
    const std::shared_ptr<erhe::scene::Node> bound_node = conflict.bound_node.lock();
    if (!bound_node) {
        return "the node is gone";
    }
    if (resolution == Conflict_resolution::remove_physics) {
        return get_binding_edit_refusal(*bound_node);
    }
    for (const Conflict_source& source : conflict.sources) {
        for (const std::weak_ptr<erhe::scene::Animation>& weak_animation : source.animations) {
            const std::shared_ptr<erhe::scene::Animation> animation = weak_animation.lock();
            if (animation && animation->is_sealed()) {
                return fmt::format("the animation '{}' is locked; turn its Edit lock off", animation->get_name());
            }
        }
    }
    return {};
}

auto make_resolution_operation(const Node_conflict& conflict, const Conflict_resolution resolution) -> std::shared_ptr<Operation>
{
    const std::shared_ptr<erhe::scene::Node> bound_node = conflict.bound_node.lock();
    if (!bound_node || !get_resolution_refusal(conflict, resolution).empty()) {
        return {};
    }
    std::vector<std::shared_ptr<Operation>> operations;
    if (resolution == Conflict_resolution::remove_physics) {
        for (const Physics_binding binding : c_physics_bindings) {
            if (carries_binding(*bound_node, binding)) {
                operations.push_back(make_unbinding_operation(bound_node, binding));
            }
        }
        return make_entry(std::move(operations), fmt::format("Remove physics of '{}'", bound_node->get_name()));
    }
    for (const std::shared_ptr<erhe::scene::Animation>& animation : get_animations(conflict)) {
        erhe::scene::Animation_state before = capture_animation_state(*animation);
        erhe::scene::Animation_state after  = before;
        remove_channels(
            after,
            [&](const erhe::scene::Animation_channel& channel) { return is_conflict_channel(conflict, *bound_node, channel); }
        );
        if (after.channels.size() != before.channels.size()) {
            operations.push_back(
                std::make_shared<Animation_structure_operation>("Remove channels", animation, std::move(before), std::move(after), Pose_after_edit::as_shown)
            );
        }
    }
    return make_entry(std::move(operations), fmt::format("Remove the channels that move '{}'", bound_node->get_name()));
}

} // namespace editor
