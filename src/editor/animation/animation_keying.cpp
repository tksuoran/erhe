#include "animation/animation_keying.hpp"

#include "animation/animation_edit.hpp"
#include "game/character_properties.hpp"
#include "game/pickup_properties.hpp"
#include "operations/animation_edit_operation.hpp"
#include "operations/property_set_operation.hpp"
#include "prefabs/instance_structure.hpp"
#include "scene/animation_physics_exclusivity.hpp"
#include "scene/node_physics.hpp"

#include "erhe_scene/animation.hpp"
#include "erhe_scene/node.hpp"

#include <algorithm>
#include <utility>

namespace editor {

namespace {

[[nodiscard]] auto keys_anything(const Keying_request& request) -> bool
{
    return request.node && (request.key_translation || request.key_rotation || request.key_scale);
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
            if (node->is_sealed() || read_only_part_refusal(*node).has_value()) {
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

} // anonymous namespace

auto get_keying_refusal(const std::vector<Keying_request>& requests) -> std::string
{
    for (const Keying_request& request : requests) {
        if (!keys_anything(request)) {
            continue;
        }
        std::string refusal = get_exclusivity_refusal({}, *request.node, Exclusivity_change::add_transform_channel);
        if (!refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

auto make_remove_body_operations(const std::vector<Keying_request>& requests) -> std::vector<std::shared_ptr<Operation>>
{
    std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
    for (const Keying_request& request : requests) {
        if (keys_anything(request) && (collect_bodies(request.node, nodes) == Body_removal::blocked)) {
            return {};
        }
    }
    std::vector<std::shared_ptr<Operation>> operations;
    const erhe::property::Dependency_property& motion_mode = Node_physics::motion_mode_property.get();
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        // In a reference instance a cleared value would uncover the template's.
        const std::optional<erhe::property::Local_state> after = node->get_reference()
            ? std::optional<erhe::property::Local_state>{erhe::property::make_value(erhe::physics::Motion_mode::e_none)}
            : std::optional<erhe::property::Local_state>{};
        operations.push_back(std::make_shared<Property_set_operation>(node, motion_mode, node->read_local_state(motion_mode), after));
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

auto key_nodes(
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
    if (bodies == Keying_bodies::refuse) {
        out_refusal = get_keying_refusal(requests);
        if (!out_refusal.empty()) {
            return {};
        }
    }

    Animation_state before = capture_animation_state(*animation.get());

    for (const Keying_request& request : requests) {
        if (!request.node) {
            continue;
        }
        // A keyed node is authored content: the editor's injected default
        // camera stops being session_only (which no save writes) the moment
        // it gets a key, so the camera and its animation reach the file.
        if ((request.node->get_flag_bits() & erhe::Item_flags::session_only) != 0) {
            request.node->disable_flag_bits(erhe::Item_flags::session_only);
        }
        const erhe::scene::Animation_path paths[3] = {
            erhe::scene::Animation_path::TRANSLATION,
            erhe::scene::Animation_path::ROTATION,
            erhe::scene::Animation_path::SCALE
        };
        const bool enabled[3] = {request.key_translation, request.key_rotation, request.key_scale};
        for (std::size_t i = 0; i < 3; ++i) {
            if (!enabled[i]) {
                continue;
            }
            const std::size_t channel_index = ensure_channel(*animation.get(), request.node, paths[i], time);
            static_cast<void>(set_key_from_node(*animation.get(), channel_index, time));
        }
    }

    Animation_state after = capture_animation_state(*animation.get());
    return std::make_shared<Animation_structure_operation>(
        "Key nodes",
        animation,
        std::move(before),
        std::move(after)
    );
}

auto delete_keys(
    const std::shared_ptr<erhe::scene::Animation>&         animation,
    const std::vector<std::shared_ptr<erhe::scene::Node>>& nodes,
    const float                                            time
) -> std::shared_ptr<Operation>
{
    if (!animation || nodes.empty()) {
        return {};
    }

    Animation_state before = capture_animation_state(*animation.get());

    bool any_deleted = false;
    for (std::size_t channel_index = 0; channel_index < animation->channels.size(); ++channel_index) {
        const erhe::scene::Animation_channel& channel = animation->channels[channel_index];
        bool targeted = false;
        for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
            if (channel.target == node) {
                targeted = true;
                break;
            }
        }
        if (!targeted) {
            continue;
        }
        any_deleted = delete_key_at_time(*animation.get(), channel_index, time) || any_deleted;
    }

    if (!any_deleted) {
        return {};
    }

    Animation_state after = capture_animation_state(*animation.get());
    return std::make_shared<Animation_structure_operation>(
        "Delete keys",
        animation,
        std::move(before),
        std::move(after)
    );
}

}
