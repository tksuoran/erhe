#include "animation/animation_keying.hpp"

#include "animation/animation_window.hpp"
#include "animation/scene_animation.hpp"
#include "app_context.hpp"
#include "assets/asset_manager.hpp"
#include "content_library/content_library.hpp"
#include "game/character_properties.hpp"
#include "game/pickup_properties.hpp"
#include "operations/animation_edit_operation.hpp"
#include "operations/compound_operation.hpp"
#include "operations/exclusivity_refusal.hpp"
#include "operations/exclusivity_resolution.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/sequence_edit_operation.hpp"
#include "scene/animation_physics_exclusivity.hpp"
#include "scene/item_lookup.hpp"
#include "scene/node_physics.hpp"
#include "scene/scene_root.hpp"

#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_edit.hpp"
#include "erhe_scene/animation_sequence.hpp"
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

// Why a sequence of the scene takes no new channel of its clips' animation: two overlapping clips would drive one property.
[[nodiscard]] auto get_sequences_channel_refusal(
    const std::vector<std::shared_ptr<erhe::scene::Animation_sequence>>& sequences,
    const erhe::scene::Animation&                                        animation,
    const erhe::Item_base&                                               item,
    const erhe::property::Dependency_property&                           property
) -> std::string
{
    for (const std::shared_ptr<erhe::scene::Animation_sequence>& sequence : sequences) {
        std::string refusal = erhe::scene::get_channel_placement_refusal(sequence->get_arrangement(), animation, item, property);
        if (!refusal.empty()) {
            return fmt::format("{} in the sequence '{}'", refusal, sequence->get_name());
        }
    }
    return {};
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
    const Scene_root* scene_root = (animation != nullptr) ? find_scene_root_for_item(context, *animation) : nullptr;
    const std::vector<std::shared_ptr<erhe::scene::Animation_sequence>> sequences = (scene_root != nullptr)
        ? get_sequences(*scene_root)
        : std::vector<std::shared_ptr<erhe::scene::Animation_sequence>>{};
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
            return fmt::format("'{}' is not in scene '{}'; key the items of one scene at a time", item.get_name(), scene_root->get_name());
        }
        std::string edit_refusal = get_item_edit_refusal(item);
        if (!edit_refusal.empty()) {
            return edit_refusal;
        }
        for (const erhe::property::Dependency_property* const property : request.properties) {
            std::string property_refusal = get_property_refusal(item, *property, bodies);
            if (property_refusal.empty() && (animation != nullptr)) {
                property_refusal = get_sequences_channel_refusal(sequences, *animation, item, *property);
            }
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
    if (!item.has_animated_value(property) || item.is_write_sealed(property) || item.get_expression(property).has_value()) {
        return false;
    }
    // The base first: dropping the layer then changes nothing that is shown.
    if (!item.set_value(property, item.get_value(property))) {
        return false;
    }
    item.clear_animated_value(property);
    return true;
}

auto can_adopt_playback_pose(const App_context& context, const erhe::Item_base& item) -> bool
{
    const Scene_animation* const playback = find_scene_animation(context, item);
    if ((playback != nullptr) && playback->is_playing()) {
        return false;
    }
    return (context.operation_stack == nullptr) || !context.operation_stack->is_any_scene_playing();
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

    erhe::scene::Animation_state                  before = capture_animation_state(*animation.get());
    std::vector<std::shared_ptr<erhe::Item_base>> authored_items;

    for (const Keying_request& request : requests) {
        if (!keys_anything(request)) {
            continue;
        }
        // A keyed item is authored content: the editor's injected default
        // camera stops being session_only (which no save writes) the moment
        // it gets a key, so the camera and its animation reach the file.
        if ((request.item->get_flag_bits() & erhe::Item_flags::session_only) != 0) {
            request.item->disable_flag_bits(erhe::Item_flags::session_only);
            authored_items.push_back(request.item);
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
        std::move(after),
        Pose_after_edit::sample,
        std::move(authored_items)
    );
}

namespace {

// The arrangement with the edit clip grown to `source_out`; with a clip of `animation` on a track of its own without one.
void place_keys(
    erhe::scene::Animation_arrangement&            arrangement,
    const std::optional<std::size_t>               edit_clip,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    const float                                    start,
    const float                                    source_out
)
{
    if (edit_clip.has_value()) {
        arrangement.clips.at(edit_clip.value()).source_out = source_out;
        return;
    }
    arrangement.tracks.push_back(erhe::scene::Animation_track{.name = animation->get_name()});
    arrangement.clips.push_back(erhe::scene::Animation_clip{animation, arrangement.tracks.size() - 1, start});
}

// Why a key at the time cannot go into the edit target of a scene that plays its sequence; empty when it can, or when the
// preview is the source. The clip may have to grow or to be made for it, which the sequence may refuse.
[[nodiscard]] auto get_sequence_keying_refusal(const Scene_animation& playback, const std::vector<Keying_request>& requests, const float time) -> std::string
{
    if (playback.get_source() == Playback_source::animation) {
        return {};
    }
    const std::shared_ptr<erhe::scene::Animation> edit_animation = playback.get_edit_animation();
    if (edit_animation && playback.get_edit_time(time).has_value()) {
        return {};
    }
    const std::optional<float> source_out = playback.get_extended_edit_time(time);
    if (edit_animation && !source_out.has_value()) {
        return playback.get_edit_time_refusal(time);
    }
    const erhe::scene::Animation_sequence& sequence     = *playback.get_sequence();
    std::string                            edit_refusal = get_item_edit_refusal(sequence);
    if (!edit_refusal.empty()) {
        return edit_refusal;
    }
    const std::shared_ptr<erhe::scene::Animation> animation   = edit_animation ? edit_animation : std::make_shared<erhe::scene::Animation>("Animation");
    erhe::scene::Animation_arrangement            arrangement = sequence.get_arrangement();
    place_keys(arrangement, edit_animation ? playback.get_edit_clip() : std::optional<std::size_t>{}, animation, time, source_out.value_or(0.0f));
    const std::size_t clip_index = edit_animation ? playback.get_edit_clip().value() : (arrangement.clips.size() - 1);
    std::string       refusal    = erhe::scene::get_placement_refusal(arrangement, clip_index, arrangement.clips[clip_index]);
    for (const Keying_request& request : requests) {
        for (const erhe::property::Dependency_property* const property : request.properties) {
            if (refusal.empty() && request.item) {
                refusal = erhe::scene::get_channel_placement_refusal(arrangement, *animation, *request.item, *property);
            }
        }
    }
    return refusal;
}

// The edit of the scene's sequence that the keys just made at the time need, applied; null when they need none.
[[nodiscard]] auto edit_sequence_for_keys(
    App_context&                                   context,
    const Scene_animation&                         playback,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    const float                                    time
) -> std::shared_ptr<Operation>
{
    if (playback.get_source() == Playback_source::animation) {
        return {};
    }
    const bool                       has_clip  = (playback.get_edit_animation() == animation);
    const std::optional<std::size_t> edit_clip = has_clip ? playback.get_edit_clip() : std::optional<std::size_t>{};
    const float                      last_time = animation->get_last_time(); // a key may have joined one close by
    if (has_clip && playback.get_edit_time(time).has_value()) {
        return {};
    }
    const std::shared_ptr<Operation> operation = std::make_shared<Sequence_edit_operation>(
        has_clip ? "Extend a clip" : "Place a new animation", playback.get_sequence(),
        [edit_clip, animation, time, last_time](Sequence_edit& edit) -> std::string {
            place_keys(edit.arrangement, edit_clip, animation, time, last_time);
            return {};
        }
    );
    operation->execute(context);
    return operation;
}

} // anonymous namespace

auto get_insert_key_offer(App_context& context, const std::vector<Keying_request>& requests, const std::optional<float> time) -> Insert_key_offer
{
    const std::vector<Keying_request>::const_iterator first     = std::find_if(requests.begin(), requests.end(), keys_anything);
    const Scene_animation* const                      playback  = (first != requests.end()) ? find_scene_animation(context, *first->item) : nullptr;
    const std::shared_ptr<erhe::scene::Animation>     target    = (playback != nullptr) ? playback->get_edit_animation() : std::shared_ptr<erhe::scene::Animation>{};
    const erhe::scene::Animation* const               animation = target.get();
    // What the removal of the bodies does not resolve comes first.
    std::string refusal = get_keying_refusal(context, animation, requests, Keying_bodies::removed_by_entry);
    if (refusal.empty() && (playback != nullptr)) {
        refusal = get_sequence_keying_refusal(*playback, requests, time.value_or(playback->get_time()));
    }
    if (!refusal.empty()) {
        return Insert_key_offer{.refusal = std::move(refusal)};
    }
    refusal = get_keying_refusal(context, animation, requests);
    const std::size_t body_count = refusal.empty() ? 0 : make_remove_body_operations(requests).size();
    return Insert_key_offer{.refusal = std::move(refusal), .removable_body_count = body_count};
}

auto get_remove_body_label(const std::size_t body_count) -> std::string
{
    return (body_count == 1) ? std::string{"Remove Body and Insert Key"} : fmt::format("Remove {} Bodies and Insert Key", body_count);
}

auto insert_keys(App_context& context, const std::vector<Keying_request>& requests, const Insert_keys_parameters& parameters) -> Insert_keys_result
{
    const std::vector<Keying_request>::const_iterator first = std::find_if(requests.begin(), requests.end(), keys_anything);
    if (first == requests.end()) {
        return {};
    }
    if (context.operation_stack->refuse_during_play("Insert Key")) {
        return Insert_keys_result{.refusal = context.operation_stack->get_refusal_notice()};
    }
    Insert_key_offer offer = get_insert_key_offer(context, requests, parameters.time);
    const bool remove_bodies = (parameters.bodies == Keying_bodies::removed_by_entry) && (offer.removable_body_count > 0);
    if (remove_bodies) {
        offer.refusal.clear();
    }
    if (offer.refusal.empty() && (parameters.entry == Key_entry::immediate)) {
        offer.refusal = context.operation_stack->get_execute_now_refusal();
    }
    if (!offer.refusal.empty()) {
        context.operation_stack->note_refusal(offer.refusal);
        return Insert_keys_result{.refusal = std::move(offer.refusal)};
    }

    Compound_operation::Parameters compound_parameters;
    if (remove_bodies) {
        compound_parameters.operations = make_remove_body_operations(requests);
    }

    // No edit target: a new animation in the scene's content library becomes it. The offer has checked that there is a scene.
    Scene_root* const                       scene_root  = find_scene_root_for_item(context, *first->item);
    Scene_animation&                        playback    = scene_root->get_scene_animation();
    const float                             time        = parameters.time.value_or(playback.get_time());
    std::shared_ptr<erhe::scene::Animation> animation   = playback.get_edit_animation();
    const bool                              is_new      = !animation;
    const bool                              in_sequence = (playback.get_source() == Playback_source::sequence);
    // A new animation of a sequence starts with its clip. The offer has checked that the edit clip reaches the time.
    const float key_time = (is_new && in_sequence)
        ? 0.0f
        : (is_new ? time : playback.get_edit_time(time).value_or(playback.get_extended_edit_time(time).value_or(time)));
    if (is_new) {
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        if (!library || (context.asset_manager == nullptr)) {
            std::string refusal = fmt::format("the scene of '{}' cannot hold an animation", first->item->get_name());
            context.operation_stack->note_refusal(refusal);
            return Insert_keys_result{.refusal = std::move(refusal)};
        }
        animation = context.asset_manager->create<erhe::scene::Animation>(*scene_root, "Animation");
        animation->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        compound_parameters.operations.push_back(
            make_library_attach_operation(
                context,
                library,
                animation,
                Gltf_source_reference{
                    .item_name = animation->get_name(),
                    .item_type = "animation"
                }
            )
        );
    }

    const std::size_t                channels_before = animation->channels.size();
    std::string                      refusal;
    const std::shared_ptr<Operation> keying_operation = key_items(
        context, animation, requests, key_time, refusal, remove_bodies ? Keying_bodies::removed_by_entry : Keying_bodies::refuse
    );
    if (!keying_operation) {
        return Insert_keys_result{.refusal = std::move(refusal)};
    }
    compound_parameters.operations.push_back(keying_operation);
    const std::shared_ptr<Operation> sequence_operation = edit_sequence_for_keys(context, playback, animation, time);
    if (sequence_operation) {
        if (sequence_operation->is_refused()) {
            keying_operation->undo(context);
            context.operation_stack->note_refusal(sequence_operation->get_error());
            return Insert_keys_result{.refusal = sequence_operation->get_error()};
        }
        compound_parameters.operations.push_back(sequence_operation);
    }

    const std::shared_ptr<Operation> entry = (compound_parameters.operations.size() == 1)
        ? keying_operation
        : std::static_pointer_cast<Operation>(std::make_shared<Compound_operation>(std::move(compound_parameters)));
    const Operation_outcome outcome = (parameters.entry == Key_entry::immediate)
        ? context.operation_stack->execute_now(entry)
        : context.operation_stack->queue(entry);
    if (outcome == Operation_outcome::refused) {
        if (sequence_operation) {
            sequence_operation->undo(context);
        }
        keying_operation->undo(context);
        return Insert_keys_result{.refusal = entry->get_error()};
    }

    if (is_new) {
        // A queued entry attaches it later, so the window could not tell its scene.
        if (in_sequence) {
            static_cast<void>(playback.set_edit_clip(playback.get_sequence()->get_arrangement().clips.size() - 1));
        } else {
            playback.set_animation(animation);
        }
        if (context.animation_window != nullptr) {
            context.animation_window->set_animation(animation);
        }
    }
    on_animation_edited(context, animation);
    return Insert_keys_result{.animation = animation, .channels_created = animation->channels.size() - channels_before, .time = time, .key_time = key_time};
}

namespace {

// The requests on the items of one scene, with the playback that holds their edit target and playhead.
class Scene_requests
{
public:
    Scene_animation*            playback{nullptr};
    std::vector<Keying_request> requests;
};

// The requests per scene; an item whose scene has no edit target is left out.
[[nodiscard]] auto split_by_edit_target(const App_context& context, const std::vector<Keying_request>& requests) -> std::vector<Scene_requests>
{
    std::vector<Scene_requests> result;
    for (const Keying_request& request : requests) {
        Scene_animation* const playback = request.item ? find_scene_animation(context, *request.item) : nullptr;
        if ((playback == nullptr) || !playback->get_edit_animation()) {
            continue;
        }
        std::vector<Scene_requests>::iterator i = std::find_if(
            result.begin(), result.end(),
            [playback](const Scene_requests& scene_requests) -> bool { return scene_requests.playback == playback; }
        );
        if (i == result.end()) {
            i = result.insert(result.end(), Scene_requests{.playback = playback, .requests = {}});
        }
        i->requests.push_back(request);
    }
    return result;
}

[[nodiscard]] auto make_entry(std::vector<std::shared_ptr<Operation>>&& operations) -> std::shared_ptr<Operation>
{
    if (operations.empty()) {
        return {};
    }
    return (operations.size() == 1)
        ? operations.front()
        : std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations)});
}

// Takes out of `edits` what takes no key, and gives the rest the value to key.
void prepare_autokey_edits(App_context& context, const Autokey_mode mode, const erhe::scene::Animation& animation, std::vector<Keying_request>& edits)
{
    for (Keying_request& edit : edits) {
        const std::vector<const erhe::property::Dependency_property*> edited = edit.properties;
        if ((mode == Autokey_mode::all_paths) && erhe::is<erhe::scene::Node>(edit.item)) {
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
                const std::string refusal = get_keying_refusal(context, &animation, {Keying_request{.item = edit.item, .properties = {property}}});
                if (first_refusal.empty()) {
                    first_refusal = refusal;
                }
                return !refusal.empty();
            }
        );
        if (!first_refusal.empty()) {
            context.operation_stack->note_refusal("Autokey: " + first_refusal);
        }
        for (const erhe::property::Dependency_property* const property : edited) {
            const bool is_keyed = std::find(edit.properties.begin(), edit.properties.end(), property) != edit.properties.end();
            if (is_keyed && edit.item->has_animated_value(*property)) {
                // A playing pose covers the edit: the key takes the edited value, which the next sample then shows.
                static_cast<void>(edit.item->set_animated_value(*property, edit.item->get_animation_base_value(*property)));
            }
        }
    }
}

} // anonymous namespace

auto make_autokey_operation(App_context& context, std::vector<Keying_request> edits) -> std::shared_ptr<Operation>
{
    const Autokey_mode mode = (context.animation_window != nullptr) ? context.animation_window->get_autokey_mode() : Autokey_mode::off;
    if (mode == Autokey_mode::off) {
        return {};
    }
    std::vector<std::shared_ptr<Operation>> operations;
    for (Scene_requests& scene_edits : split_by_edit_target(context, edits)) {
        const Scene_animation&                        playback  = *scene_edits.playback;
        const std::shared_ptr<erhe::scene::Animation> animation = playback.get_edit_animation();
        const float                                   time      = playback.get_time();
        std::optional<float>                          key_time  = playback.get_edit_time(time);
        if (!key_time.has_value()) {
            key_time = playback.get_extended_edit_time(time);
        }
        const std::string sequence_refusal = get_sequence_keying_refusal(playback, {}, time);
        if (!sequence_refusal.empty() || !key_time.has_value()) {
            context.operation_stack->note_refusal("Autokey: " + (sequence_refusal.empty() ? playback.get_edit_time_refusal(time) : sequence_refusal));
            continue;
        }
        prepare_autokey_edits(context, mode, *animation, scene_edits.requests);
        std::string                refusal;
        std::shared_ptr<Operation> operation = key_items(context, animation, scene_edits.requests, key_time.value(), refusal);
        if (!operation) {
            continue;
        }
        std::shared_ptr<Operation> sequence_operation = edit_sequence_for_keys(context, playback, animation, time);
        if (sequence_operation && sequence_operation->is_refused()) {
            operation->undo(context);
            context.operation_stack->note_refusal("Autokey: " + sequence_operation->get_error());
            continue;
        }
        on_animation_edited(context, animation);
        operations.push_back(std::move(operation));
        if (sequence_operation) {
            operations.push_back(std::move(sequence_operation));
        }
    }
    return make_entry(std::move(operations));
}

namespace {

// Why keys or channels of the requested items cannot be taken out of the animation.
[[nodiscard]] auto get_removal_refusal(const erhe::scene::Animation& animation, const std::vector<Keying_request>& requests) -> std::string
{
    if (animation.is_sealed()) {
        return get_item_edit_refusal(animation);
    }
    for (const Keying_request& request : requests) {
        std::string refusal = request.item ? get_item_edit_refusal(*request.item) : std::string{};
        if (!refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

// A request without properties names every channel of its item.
[[nodiscard]] auto is_requested(const erhe::scene::Animation_channel& channel, const std::vector<Keying_request>& requests) -> bool
{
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
}

// The requests per scene, or none with the first reason why one cannot be edited in `out_refusal`.
[[nodiscard]] auto split_for_removal(const App_context& context, const std::vector<Keying_request>& requests, std::string& out_refusal) -> std::vector<Scene_requests>
{
    out_refusal.clear();
    std::vector<Scene_requests> result = split_by_edit_target(context, requests);
    for (const Scene_requests& scene_requests : result) {
        out_refusal = get_removal_refusal(*scene_requests.playback->get_edit_animation(), scene_requests.requests);
        if (!out_refusal.empty()) {
            return {};
        }
    }
    return result;
}

} // anonymous namespace

auto make_remove_channels_operation(
    const App_context&                 context,
    const std::vector<Keying_request>& requests,
    std::string&                       out_refusal
) -> std::shared_ptr<Operation>
{
    std::vector<std::shared_ptr<Operation>> operations;
    for (const Scene_requests& scene_requests : split_for_removal(context, requests, out_refusal)) {
        const std::shared_ptr<erhe::scene::Animation> animation = scene_requests.playback->get_edit_animation();
        erhe::scene::Animation_state before = capture_animation_state(*animation);
        erhe::scene::Animation_state after  = before;
        erhe::scene::remove_channels(
            after,
            [&scene_requests](const erhe::scene::Animation_channel& channel) -> bool { return is_requested(channel, scene_requests.requests); }
        );
        if (after.channels.size() == before.channels.size()) {
            continue;
        }
        operations.push_back(
            std::make_shared<Animation_structure_operation>(
                "Remove channels", animation, std::move(before), std::move(after), Pose_after_edit::as_shown
            )
        );
    }
    return make_entry(std::move(operations));
}

auto delete_keys(
    const App_context&                 context,
    const std::vector<Keying_request>& requests,
    const std::optional<float>         time,
    std::string&                       out_refusal
) -> std::shared_ptr<Operation>
{
    const std::vector<Scene_requests> scenes = split_for_removal(context, requests, out_refusal);
    for (const Scene_requests& scene_requests : scenes) {
        const Scene_animation& playback = *scene_requests.playback;
        const float            at       = time.value_or(playback.get_time());
        if (!playback.get_edit_time(at).has_value()) {
            out_refusal = playback.get_edit_time_refusal(at);
            return {};
        }
    }
    std::vector<std::shared_ptr<Operation>> operations;
    for (const Scene_requests& scene_requests : scenes) {
        const Scene_animation&                        playback  = *scene_requests.playback;
        const std::shared_ptr<erhe::scene::Animation> animation = playback.get_edit_animation();
        const std::optional<float>                    key_time  = playback.get_edit_time(time.value_or(playback.get_time()));
        erhe::scene::Animation_state                  before    = capture_animation_state(*animation);

        bool any_deleted = false;
        for (std::size_t channel_index = 0; channel_index < animation->channels.size(); ++channel_index) {
            if (is_requested(animation->channels[channel_index], scene_requests.requests)) {
                any_deleted = delete_key_at_time(*animation, channel_index, key_time.value()) || any_deleted;
            }
        }
        if (!any_deleted) {
            continue;
        }
        operations.push_back(
            std::make_shared<Animation_structure_operation>("Delete keys", animation, std::move(before), capture_animation_state(*animation))
        );
        on_animation_edited(context, animation);
    }
    return make_entry(std::move(operations));
}

}
