#include "animation/animation_keying.hpp"

#include "animation/animation_player.hpp"
#include "app_context.hpp"
#include "game/character_properties.hpp"
#include "game/pickup_properties.hpp"
#include "operations/animation_edit_operation.hpp"
#include "operations/exclusivity_refusal.hpp"
#include "operations/exclusivity_resolution.hpp"
#include "operations/operation_stack.hpp"
#include "scene/animation_physics_exclusivity.hpp"
#include "scene/item_lookup.hpp"
#include "scene/node_physics.hpp"
#include "scene/scene_root.hpp"

#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_edit.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>

namespace editor {

namespace {

[[nodiscard]] auto keys_anything(const Keying_request& request) -> bool
{
    return request.item && !request.properties.empty();
}

enum class Body_removal : unsigned int {
    possible = 0,
    blocked
};

// The nodes with a rigid body at and below `item`, each once.
auto collect_bodies(const std::shared_ptr<erhe::Hierarchy>& item, std::vector<std::shared_ptr<erhe::scene::Node>>& out_nodes) -> Body_removal
{
    const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
    if (node) {
        if (carries_character(*node) || carries_pickup(*node)) {
            return Body_removal::blocked;
        }
        if (carries_node_physics(*node)) {
            if (!get_item_edit_refusal(*node).empty()) {
                return Body_removal::blocked;
            }
            if (std::find(out_nodes.begin(), out_nodes.end(), node) == out_nodes.end()) {
                out_nodes.push_back(node);
            }
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item->get_children()) {
        if (collect_bodies(child, out_nodes) == Body_removal::blocked) {
            return Body_removal::blocked;
        }
    }
    return Body_removal::possible;
}

constexpr erhe::scene::Animation_path c_transform_paths[] = {
    erhe::scene::Animation_path::TRANSLATION,
    erhe::scene::Animation_path::ROTATION,
    erhe::scene::Animation_path::SCALE
};

[[nodiscard]] auto is_transform_property(const erhe::property::Dependency_property& property) -> bool
{
    return std::any_of(
        std::begin(c_transform_paths), std::end(c_transform_paths),
        [&property](const erhe::scene::Animation_path path) -> bool { return erhe::scene::get_transform_property(path) == &property; }
    );
}

// What the item and the property say, whatever the animation.
[[nodiscard]] auto get_property_refusal(const erhe::Item_base& item, const erhe::property::Dependency_property& property, const Keying_bodies bodies) -> std::string
{
    const std::string_view animation_refusal = erhe::scene::get_animation_refusal(item, property);
    if (!animation_refusal.empty()) {
        return fmt::format(
            "'{}' of '{}' takes no key: {}",
            erhe::property::Property_registry::get().qualified_name(item, property), item.get_name(), animation_refusal
        );
    }
    const erhe::Hierarchy* const hierarchy = (bodies == Keying_bodies::refuse) ? dynamic_cast<const erhe::Hierarchy*>(&item) : nullptr;
    if (hierarchy != nullptr) {
        const Exclusivity_change change = is_transform_property(property) ? Exclusivity_change::add_transform_channel : Exclusivity_change::add_channel;
        std::string exclusivity_refusal = get_exclusivity_refusal({}, *hierarchy, change);
        if (!exclusivity_refusal.empty()) {
            return exclusivity_refusal;
        }
    }
    return get_channel_expression_refusal(item, property);
}

} // anonymous namespace

auto get_keying_refusal(
    App_context&                        context,
    const erhe::scene::Animation* const animation,
    const std::vector<Keying_request>&  requests,
    const Keying_bodies                 bodies
) -> std::string
{
    if ((animation != nullptr) && animation->is_sealed()) {
        return get_item_edit_refusal(*animation);
    }
    // A new animation is in no scene until the entry that keys it attaches it: the items say which.
    const Scene_root* const animation_scene = (animation != nullptr) ? find_scene_root_for_item(context, *animation) : nullptr;
    const Scene_root*       scene_root      = animation_scene;
    for (const Keying_request& request : requests) {
        if (!keys_anything(request)) {
            continue;
        }
        const erhe::Item_base& item = *request.item;
        if (scene_root == nullptr) {
            scene_root = find_scene_root_for_item(context, item);
            if (scene_root == nullptr) {
                return fmt::format("'{}' is in no open scene", item.get_name());
            }
        }
        if (!is_item_of_scene(context, item, *scene_root)) {
            return (animation_scene != nullptr)
                ? fmt::format(
                    "'{}' is not in scene '{}' of the animation '{}'; target an animation of its own scene to key it",
                    item.get_name(), scene_root->get_name(), animation->get_name()
                )
                : fmt::format("'{}' is not in scene '{}'; key the items of one scene at a time", item.get_name(), scene_root->get_name());
        }
        std::string edit_refusal = get_item_edit_refusal(item);
        if (!edit_refusal.empty()) {
            return edit_refusal;
        }
        for (const erhe::property::Dependency_property* const property : request.properties) {
            std::string property_refusal = get_property_refusal(item, *property, bodies);
            if (!property_refusal.empty()) {
                return property_refusal;
            }
        }
    }
    return {};
}

auto make_remove_body_operations(const std::vector<Keying_request>& requests) -> std::vector<std::shared_ptr<Operation>>
{
    std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
    for (const Keying_request& request : requests) {
        const std::shared_ptr<erhe::Hierarchy> hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(request.item);
        if (keys_anything(request) && hierarchy && (collect_bodies(hierarchy, nodes) == Body_removal::blocked)) {
            return {};
        }
    }
    std::vector<std::shared_ptr<Operation>> operations;
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        operations.push_back(make_unbinding_operation(node, Physics_binding::rigid_body));
    }
    return operations;
}

auto c_str(const Autokey_mode mode) -> const char*
{
    switch (mode) {
        case Autokey_mode::off:            return "Off";
        case Autokey_mode::modified_paths: return "Modified";
        case Autokey_mode::all_paths:      return "All";
        default:                           return "?";
    }
}

auto adopt_playback_pose(erhe::scene::Node& node) -> bool
{
    if (!node.is_local_transform_animated()) {
        return false;
    }
    const erhe::scene::Trs_transform pose = node.parent_from_node_transform();
    node.clear_animated_local_transform();
    node.set_parent_from_node(pose);
    return true;
}

auto adopt_playback_value(erhe::Item_base& item, const erhe::property::Dependency_property& property) -> bool
{
    erhe::scene::Node* const node = is_transform_property(property) ? dynamic_cast<erhe::scene::Node*>(&item) : nullptr;
    if (node != nullptr) {
        return adopt_playback_pose(*node);
    }
    if (!item.has_animated_value(property) || item.is_write_sealed(property) || item.get_expression(property).has_value()) {
        return false;
    }
    const erhe::property::Property_value value = item.get_value(property);
    item.clear_animated_value(property);
    return item.set_value(property, value);
}

auto key_items(
    App_context&                                   context,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    const std::vector<Keying_request>&             requests,
    const float                                    time,
    std::string&                                   out_refusal,
    const Keying_bodies                            bodies
) -> std::shared_ptr<Operation>
{
    out_refusal.clear();
    if (!animation || !std::any_of(requests.begin(), requests.end(), keys_anything)) {
        return {};
    }
    out_refusal = get_keying_refusal(context, animation.get(), requests, bodies);
    if (!out_refusal.empty()) {
        return {};
    }

    erhe::scene::Animation_state before = capture_animation_state(*animation.get());

    for (const Keying_request& request : requests) {
        if (!keys_anything(request)) {
            continue;
        }
        // A keyed item is authored content: the editor's injected default
        // camera stops being session_only (which no save writes) the moment
        // it gets a key, so the camera and its animation reach the file.
        if ((request.item->get_flag_bits() & erhe::Item_flags::session_only) != 0) {
            request.item->disable_flag_bits(erhe::Item_flags::session_only);
        }
        for (const erhe::property::Dependency_property* const property : request.properties) {
            const std::size_t channel_index = erhe::scene::ensure_channel(*animation.get(), request.item, *property, time);
            static_cast<void>(erhe::scene::set_key_from_target(*animation.get(), channel_index, time));
        }
    }

    erhe::scene::Animation_state after = capture_animation_state(*animation.get());
    return std::make_shared<Animation_structure_operation>(
        "Key items",
        animation,
        std::move(before),
        std::move(after)
    );
}

auto make_autokey_operation(App_context& context, std::vector<Keying_request> edits) -> std::shared_ptr<Operation>
{
    Animation_player* const player = context.animation_player;
    if ((player == nullptr) || (player->get_autokey_mode() == Autokey_mode::off) || !player->get_animation()) {
        return {};
    }
    const std::shared_ptr<erhe::scene::Animation> animation = player->get_animation();
    for (Keying_request& edit : edits) {
        if (!edit.item) {
            continue;
        }
        if ((player->get_autokey_mode() == Autokey_mode::all_paths) && erhe::is<erhe::scene::Node>(edit.item)) {
            for (const erhe::scene::Animation_path path : c_transform_paths) {
                const erhe::property::Dependency_property* const property = erhe::scene::get_transform_property(path);
                if (std::find(edit.properties.begin(), edit.properties.end(), property) == edit.properties.end()) {
                    edit.properties.push_back(property);
                }
            }
        }
        std::string first_refusal;
        std::erase_if(
            edit.properties,
            [&context, &animation, &edit, &first_refusal](const erhe::property::Dependency_property* const property) -> bool {
                const std::string refusal = get_keying_refusal(context, animation.get(), {Keying_request{.item = edit.item, .properties = {property}}});
                if (first_refusal.empty()) {
                    first_refusal = refusal;
                }
                return !refusal.empty();
            }
        );
        if (!first_refusal.empty()) {
            context.operation_stack->note_refusal("Autokey: " + first_refusal);
        }
    }
    std::string                refusal;
    std::shared_ptr<Operation> operation = key_items(context, animation, edits, player->get_time(), refusal);
    if (operation) {
        player->on_animation_edited(animation);
    }
    return operation;
}

auto delete_keys(
    const std::shared_ptr<erhe::scene::Animation>& animation,
    const std::vector<Keying_request>&             requests,
    const float                                    time,
    std::string&                                   out_refusal
) -> std::shared_ptr<Operation>
{
    out_refusal.clear();
    if (!animation || requests.empty()) {
        return {};
    }
    if (animation->is_sealed()) {
        out_refusal = get_item_edit_refusal(*animation);
        return {};
    }
    for (const Keying_request& request : requests) {
        if (request.item) {
            out_refusal = get_item_edit_refusal(*request.item);
            if (!out_refusal.empty()) {
                return {};
            }
        }
    }

    const auto is_requested = [&requests](const erhe::scene::Animation_channel& channel) -> bool {
        return std::any_of(
            requests.begin(), requests.end(),
            [&channel](const Keying_request& request) -> bool {
                return
                    request.item && (channel.target == request.item) &&
                    (
                        request.properties.empty() ||
                        (std::find(request.properties.begin(), request.properties.end(), channel.property) != request.properties.end())
                    );
            }
        );
    };

    erhe::scene::Animation_state before = capture_animation_state(*animation.get());

    bool any_deleted = false;
    for (std::size_t channel_index = 0; channel_index < animation->channels.size(); ++channel_index) {
        if (is_requested(animation->channels[channel_index])) {
            any_deleted = delete_key_at_time(*animation.get(), channel_index, time) || any_deleted;
        }
    }

    if (!any_deleted) {
        return {};
    }

    erhe::scene::Animation_state after = capture_animation_state(*animation.get());
    return std::make_shared<Animation_structure_operation>(
        "Delete keys",
        animation,
        std::move(before),
        std::move(after)
    );
}

}
