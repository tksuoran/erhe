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
#include <set>
#include <unordered_set>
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

namespace {

// One key to make: the value is the one the property had when the keying was asked for.
class Key_value
{
public:
    std::shared_ptr<erhe::Item_base>           item;
    const erhe::property::Dependency_property* property{nullptr};
    glm::vec4                                  value   {0.0f};
};

[[nodiscard]] auto get_key_values(const std::vector<Keying_request>& requests) -> std::vector<Key_value>
{
    std::vector<Key_value> values;
    for (const Keying_request& request : requests) {
        for (const erhe::property::Dependency_property* const property : request.properties) {
            if (request.item) {
                values.push_back(Key_value{.item = request.item, .property = property, .value = erhe::scene::get_key_value(*request.item, *property)});
            }
        }
    }
    return values;
}

// Writes the keys when it executes. It asks the funnel again then, since an earlier entry may have changed the answer.
[[nodiscard]] auto make_keying_operation(const std::shared_ptr<erhe::scene::Animation>& animation, std::vector<Key_value>&& values, const float time) -> std::shared_ptr<Operation>
{
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    std::vector<Keying_request>                   requests;
    for (const Key_value& value : values) {
        items.push_back(value.item);
        requests.push_back(Keying_request{.item = value.item, .properties = {value.property}});
    }
    return std::make_shared<Animation_structure_operation>(
        "Key items", animation,
        [values = std::move(values), requests = std::move(requests), time](App_context& context, erhe::scene::Animation& edited) -> std::string {
            if (find_scene_root_for_item(context, edited) == nullptr) {
                return fmt::format("'{}' is in no open scene", edited.get_name());
            }
            std::string refusal = get_keying_refusal(context, &edited, requests);
            if (!refusal.empty()) {
                return refusal;
            }
            for (const Key_value& value : values) {
                const std::size_t channel_index = erhe::scene::ensure_channel(edited, value.item, *value.property, time, value.value);
                static_cast<void>(erhe::scene::set_key(edited, channel_index, time, value.value));
            }
            return {};
        },
        Pose_after_edit::sample,
        std::move(items)
    );
}

// The channels the requests add to the animation, or to a new one when it is null.
[[nodiscard]] auto count_missing_channels(const erhe::scene::Animation* const animation, const std::vector<Keying_request>& requests) -> std::size_t
{
    std::set<std::pair<const erhe::Item_base*, const erhe::property::Dependency_property*>> missing;
    for (const Keying_request& request : requests) {
        for (const erhe::property::Dependency_property* const property : request.properties) {
            std::size_t channel_index = 0;
            if (request.item && ((animation == nullptr) || !erhe::scene::find_channel(*animation, request.item.get(), property, channel_index))) {
                missing.emplace(request.item.get(), property);
            }
        }
    }
    return missing.size();
}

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
[[nodiscard]] auto get_sequence_keying_refusal(
    const Scene_animation& playback, const std::vector<Keying_request>& requests, const float time,
    const std::shared_ptr<erhe::scene::Animation>& edit_animation
) -> std::string
{
    if ((playback.get_source() == Playback_source::animation) || (edit_animation && (edit_animation != playback.get_edit_animation()))) {
        return {};
    }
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

// The edit of the scene's sequence that keys at the time need, after the operation that makes them; null when they need none.
[[nodiscard]] auto make_sequence_operation(
    App_context&                                   context,
    const Scene_animation&                         playback,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    const float                                    time
) -> std::shared_ptr<Operation>
{
    if (playback.get_source() == Playback_source::animation) {
        return {};
    }
    const bool has_clip = (playback.get_edit_animation() == animation);
    if (has_clip && playback.get_edit_time(time).has_value()) {
        return {};
    }
    const std::shared_ptr<erhe::scene::Animation_sequence> sequence = playback.get_sequence();
    return std::make_shared<Sequence_edit_operation>(
        has_clip ? "Extend a clip" : "Place a new animation", sequence,
        [&context, sequence, animation, time, has_clip](Sequence_edit& edit) -> std::string {
            std::optional<std::size_t> edit_clip;
            if (has_clip) { // asked now: an earlier entry may have moved it or taken it out
                const Scene_animation* const current = find_scene_animation(context, *sequence);
                edit_clip = (current != nullptr) ? current->get_edit_clip() : std::optional<std::size_t>{};
                if (!edit_clip.has_value() || (edit.arrangement.clips.at(edit_clip.value()).animation.lock() != animation)) {
                    return fmt::format("the clip of '{}' that takes the keys is gone", animation->get_name());
                }
            }
            place_keys(edit.arrangement, edit_clip, animation, time, animation->get_last_time()); // a key may have joined one close by
            return {};
        }
    );
}

// The last operation of the entry that makes an animation: it becomes the edit target and what the window shows. The undo
// stack does not hold that choice, so the undo only loses it and a redo does not make it again.
class Target_new_animation_operation : public Operation
{
public:
    explicit Target_new_animation_operation(const std::shared_ptr<erhe::scene::Animation>& animation)
        : m_animation{animation}
    {
        set_description(fmt::format("[{}] Choose animation '{}' for the next keys", get_serial(), animation->get_name()));
    }

    // Implements Operation
    void execute(App_context& context) override
    {
        Scene_animation* const playback = m_has_run ? nullptr : find_scene_animation(context, *m_animation);
        m_has_run = true;
        if (playback == nullptr) {
            return;
        }
        if (playback->get_source() == Playback_source::sequence) {
            const std::vector<erhe::scene::Animation_clip>& clips = playback->get_sequence()->get_arrangement().clips;
            if (!clips.empty() && (clips.back().animation.lock() == m_animation)) {
                static_cast<void>(playback->set_edit_clip(clips.size() - 1)); // a clip of the source: not refused
            }
        } else {
            playback->set_animation(m_animation);
        }
        if (context.animation_window != nullptr) {
            context.animation_window->set_animation(m_animation);
        }
        on_animation_edited(context, m_animation);
    }
    void undo(App_context&) override {}

private:
    std::shared_ptr<erhe::scene::Animation> m_animation;
    bool                                    m_has_run{false};
};

// The keys of a finished edit, in the entry of the edit: refused keys leave the edit standing.
class Autokey_operation : public Operation
{
public:
    explicit Autokey_operation(std::vector<std::shared_ptr<Operation>>&& operations)
        : m_keys{Compound_operation::Parameters{.operations = std::move(operations)}}
    {
        set_description(fmt::format("[{}] Autokey ({})", get_serial(), m_keys.describe()));
    }

    // Implements Operation
    void execute(App_context& context) override
    {
        if (m_keys.is_refused()) {
            return;
        }
        m_keys.execute(context);
        if (m_keys.is_refused()) {
            context.operation_stack->note_refusal("Autokey: " + m_keys.get_error());
        }
    }
    void undo(App_context& context) override
    {
        if (!m_keys.is_refused()) {
            m_keys.undo(context);
        }
    }
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override
    {
        m_keys.collect_item_references(out_items);
    }

private:
    Compound_operation m_keys;
};

} // anonymous namespace

auto get_insert_key_offer(
    App_context& context, const std::vector<Keying_request>& requests, const std::optional<float> time, const Keying_target& choice
) -> Insert_key_offer
{
    const std::vector<Keying_request>::const_iterator first     = std::find_if(requests.begin(), requests.end(), keys_anything);
    const Scene_animation* const                      playback  = (first != requests.end()) ? find_scene_animation(context, *first->item) : nullptr;
    const std::shared_ptr<erhe::scene::Animation> target = choice.has_value()
        ? choice.value()
        : ((playback != nullptr) ? playback->get_edit_animation() : std::shared_ptr<erhe::scene::Animation>{});
    const erhe::scene::Animation* const animation = target.get();
    // What the removal of the bodies does not resolve comes first.
    std::string refusal = get_keying_refusal(context, animation, requests, Keying_bodies::removed_by_entry);
    if (refusal.empty() && (playback != nullptr)) {
        refusal = get_sequence_keying_refusal(*playback, requests, time.value_or(playback->get_time()), target);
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
    Insert_key_offer offer = get_insert_key_offer(context, requests, parameters.time, parameters.target);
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
    const std::shared_ptr<erhe::scene::Animation> edit_animation = playback.get_edit_animation();
    std::shared_ptr<erhe::scene::Animation> animation = parameters.target.value_or(edit_animation);
    const bool is_new      = !animation;
    const bool in_sequence = (playback.get_source() == Playback_source::sequence);
    const bool use_clip    = in_sequence && (is_new || (animation == edit_animation));

    float key_time = time;
    if (use_clip) {
        key_time = is_new ? 0.0f : playback.get_edit_time(time).value_or(playback.get_extended_edit_time(time).value_or(time));
    }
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

    Insert_keys_result result{
        .refusal          = {},
        .animation        = animation,
        .channels_created = count_missing_channels(animation.get(), requests),
        .time             = time,
        .key_time         = key_time
    };
    compound_parameters.operations.push_back(make_keying_operation(animation, get_key_values(requests), key_time));
    if (use_clip) {
        std::shared_ptr<Operation> sequence_operation = make_sequence_operation(context, playback, animation, time);
        if (sequence_operation) {
            compound_parameters.operations.push_back(std::move(sequence_operation));
        }
    }
    if (is_new) {
        compound_parameters.operations.push_back(std::make_shared<Target_new_animation_operation>(animation));
    }

    const std::shared_ptr<Operation> entry = (compound_parameters.operations.size() == 1)
        ? compound_parameters.operations.front()
        : std::static_pointer_cast<Operation>(std::make_shared<Compound_operation>(std::move(compound_parameters)));
    const Operation_outcome outcome = (parameters.entry == Key_entry::immediate)
        ? context.operation_stack->execute_now(entry)
        : context.operation_stack->queue(entry);
    return (outcome == Operation_outcome::refused) ? Insert_keys_result{.refusal = entry->get_error()} : result;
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

// The keys of the edits that can be made, in the order of the edits.
[[nodiscard]] auto get_autokey_values(App_context& context, const Autokey_mode mode, const erhe::scene::Animation& animation, const std::vector<Keying_request>& edits) -> std::vector<Key_value>
{
    std::vector<Key_value> values;
    for (const Keying_request& edit : edits) {
        Keying_request keyed = edit;
        if ((mode == Autokey_mode::all_paths) && erhe::is<erhe::scene::Node>(edit.item)) {
            for (const erhe::scene::Animation_path path : c_transform_paths) {
                const erhe::property::Dependency_property* const property = erhe::scene::get_transform_property(path);
                if (std::find(keyed.properties.begin(), keyed.properties.end(), property) == keyed.properties.end()) {
                    keyed.properties.push_back(property);
                }
            }
        }
        std::string first_refusal;
        std::erase_if(
            keyed.properties,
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
        for (Key_value& value : get_key_values({keyed})) {
            const bool is_edited = std::find(edit.properties.begin(), edit.properties.end(), value.property) != edit.properties.end();
            if (is_edited && edit.item->has_animated_value(*value.property)) {
                // A playing pose covers the edit: the key takes the edited value, which the next sample then shows.
                value.value = erhe::scene::pack_property_value(edit.item->get_animation_base_value(*value.property));
            }
            values.push_back(std::move(value));
        }
    }
    return values;
}

} // anonymous namespace

auto make_autokey_operation(App_context& context, std::vector<Keying_request> edits) -> std::shared_ptr<Operation>
{
    const Autokey_mode mode = (context.animation_window != nullptr) ? context.animation_window->get_autokey_mode() : Autokey_mode::off;
    if (mode == Autokey_mode::off) {
        return {};
    }
    std::vector<std::shared_ptr<Operation>> operations;
    for (const Scene_requests& scene_edits : split_by_edit_target(context, edits)) {
        const Scene_animation&                        playback  = *scene_edits.playback;
        const std::shared_ptr<erhe::scene::Animation> animation = playback.get_edit_animation();
        const float                                   time      = playback.get_time();
        std::optional<float>                          key_time  = playback.get_edit_time(time);
        if (!key_time.has_value()) {
            key_time = playback.get_extended_edit_time(time);
        }
        const std::string sequence_refusal = get_sequence_keying_refusal(playback, {}, time, animation);
        if (!sequence_refusal.empty() || !key_time.has_value()) {
            context.operation_stack->note_refusal("Autokey: " + (sequence_refusal.empty() ? playback.get_edit_time_refusal(time) : sequence_refusal));
            continue;
        }
        std::vector<Key_value> values = get_autokey_values(context, mode, *animation, scene_edits.requests);
        if (values.empty()) {
            continue;
        }
        std::vector<std::shared_ptr<Operation>> keys{make_keying_operation(animation, std::move(values), key_time.value())};
        std::shared_ptr<Operation>              sequence_operation = make_sequence_operation(context, playback, animation, time);
        if (sequence_operation) {
            keys.push_back(std::move(sequence_operation));
        }
        operations.push_back(std::make_shared<Autokey_operation>(std::move(keys)));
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
        std::shared_ptr<Operation> removal = make_channel_removal_operation(
            scene_requests.playback->get_edit_animation(),
            [requested = scene_requests.requests](const erhe::scene::Animation_channel& channel) -> bool { return is_requested(channel, requested); }
        );
        if (removal) {
            operations.push_back(std::move(removal));
        }
    }
    return make_entry(std::move(operations));
}

auto make_delete_keys_operation(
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
        bool any_key = false;
        for (std::size_t channel_index = 0, end = animation->channels.size(); (channel_index < end) && !any_key; ++channel_index) {
            const erhe::scene::Animation_channel& channel = animation->channels[channel_index];
            any_key =
                is_requested(channel, scene_requests.requests) &&
                (animation->samplers.at(channel.sampler_index).timestamps.size() > 1) && // the last key stays
                erhe::scene::find_key_at_time(*animation, channel_index, key_time.value()).has_value();
        }
        if (!any_key) {
            continue;
        }
        operations.push_back(
            std::make_shared<Animation_structure_operation>(
                "Delete keys", animation,
                [requested = scene_requests.requests, time_in_animation = key_time.value()](App_context&, erhe::scene::Animation& edited) -> std::string {
                    bool any_deleted = false;
                    for (std::size_t channel_index = 0; channel_index < edited.channels.size(); ++channel_index) {
                        if (is_requested(edited.channels[channel_index], requested)) {
                            any_deleted = delete_key_at_time(edited, channel_index, time_in_animation) || any_deleted;
                        }
                    }
                    return any_deleted ? std::string{} : fmt::format("'{}' has no key to delete there any more", edited.get_name());
                },
                Pose_after_edit::sample
            )
        );
    }
    return make_entry(std::move(operations));
}

}
