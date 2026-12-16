#include "operations/sequence_edit_operation.hpp"

#include "animation/scene_animation.hpp"
#include "animation/timeline_window.hpp"
#include "app_context.hpp"
#include "assets/asset_manager.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "operations/compound_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/property_set_operation.hpp"
#include "scene/scene_root.hpp"

#include "erhe_item/hierarchy.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <mutex>
#include <optional>
#include <utility>

namespace editor {

void Sequence_edit::remove_clip(const std::size_t clip_index)
{
    ERHE_VERIFY(clip_index < arrangement.clips.size());
    arrangement.clips.erase(arrangement.clips.begin() + static_cast<std::ptrdiff_t>(clip_index));
    std::size_t index_before = clip_index;
    for (const std::size_t removed : removed_clips) {
        if (removed <= index_before) {
            ++index_before;
        }
    }
    removed_clips.insert(std::upper_bound(removed_clips.begin(), removed_clips.end(), index_before), index_before);
}

auto replace_arrangement(
    App_context&                       context,
    erhe::scene::Animation_sequence&   sequence,
    erhe::scene::Animation_arrangement arrangement,
    const std::span<const std::size_t> removed_clips,
    const std::span<const std::size_t> added_clips
) -> std::string
{
    std::string refusal = sequence.set_arrangement(std::move(arrangement)); // tells the playback that plays it
    if (!refusal.empty()) {
        return refusal;
    }
    Scene_root* const scene_root = dynamic_cast<Scene_root*>(sequence.get_item_host());
    if ((scene_root != nullptr) && (scene_root->get_scene_animation().get_sequence().get() == &sequence)) {
        scene_root->get_scene_animation().on_clips_changed(removed_clips, added_clips);
    }
    if (context.timeline_window != nullptr) {
        context.timeline_window->on_clips_changed(sequence, removed_clips, added_clips);
    }
    return {};
}

Sequence_edit_operation::Sequence_edit_operation(
    const std::string_view                                  label,
    const std::shared_ptr<erhe::scene::Animation_sequence>& sequence,
    Sequence_edit_function                                  edit
)
    : m_sequence{sequence}
    , m_edit    {std::move(edit)}
{
    ERHE_VERIFY(m_sequence);
    set_description(fmt::format("[{}] {} of sequence '{}'", get_serial(), label, m_sequence->get_name()));
}

Sequence_edit_operation::Sequence_edit_operation(
    const std::string_view                                  label,
    const std::shared_ptr<erhe::scene::Animation_sequence>& sequence,
    erhe::scene::Animation_arrangement                      before
)
    : m_sequence{sequence}
    , m_before  {std::move(before)}
    , m_after   {sequence->get_arrangement()}
{
    ERHE_VERIFY(m_after.clips.size() >= m_before.clips.size());
    for (std::size_t i = m_before.clips.size(), end = m_after.clips.size(); i < end; ++i) {
        m_added_clips.push_back(i);
    }
    m_is_applied = true;
    set_description(fmt::format("[{}] {} of sequence '{}'", get_serial(), label, m_sequence->get_name()));
}

void Sequence_edit_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());
    if (m_is_applied) {
        m_is_applied = false;
        if (context.asset_manager != nullptr) {
            context.asset_manager->mark_item_dirty(*m_sequence);
        }
        return;
    }
    if (m_edit) {
        Sequence_edit edit{.arrangement = m_sequence->get_arrangement(), .removed_clips = {}};
        m_before = edit.arrangement;
        std::string refusal = m_edit(edit);
        if (refusal.empty()) {
            std::vector<std::size_t> added;
            for (std::size_t i = m_before.clips.size() - edit.removed_clips.size(), end = edit.arrangement.clips.size(); i < end; ++i) {
                added.push_back(i);
            }
            refusal = apply(context, edit.arrangement, edit.removed_clips, added);
            m_added_clips = std::move(added);
        }
        if (!refusal.empty()) {
            set_refused(std::move(refusal));
            return;
        }
        m_after         = std::move(edit.arrangement);
        m_removed_clips = std::move(edit.removed_clips);
        m_edit          = {};
        return;
    }
    const std::string refusal = apply(context, m_after, m_removed_clips, m_added_clips);
    if (!refusal.empty()) {
        log_operations->error("{}: the redo was refused: {}", describe(), refusal);
    }
}

void Sequence_edit_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo {}", describe());
    const std::string refusal = apply(context, m_before, m_added_clips, m_removed_clips);
    if (!refusal.empty()) {
        log_operations->error("{}: the undo was refused: {}", describe(), refusal);
    }
}

auto Sequence_edit_operation::apply(
    App_context&                              context,
    const erhe::scene::Animation_arrangement& arrangement,
    const std::span<const std::size_t>        removed_clips,
    const std::span<const std::size_t>        added_clips
) const -> std::string
{
    std::string refusal = replace_arrangement(context, *m_sequence, arrangement, removed_clips, added_clips);
    if (refusal.empty() && (context.asset_manager != nullptr)) {
        context.asset_manager->mark_item_dirty(*m_sequence);
    }
    return refusal;
}

void Sequence_edit_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_sequence.get());
}

auto make_sequence_insert_operation(
    App_context&                                            context,
    Scene_root&                                             scene_root,
    const std::shared_ptr<erhe::scene::Animation_sequence>& sequence,
    const std::shared_ptr<erhe::Hierarchy>&                 parent
) -> std::shared_ptr<Operation>
{
    sequence->enable_flag_bits(erhe::Item_flags::show_in_ui);
    Compound_operation::Parameters compound;
    compound.operations.push_back(make_resource_insert_operation(context, scene_root.get_content_library(), sequence, parent));
    if (!scene_root.get_scene_animation().get_sequence()) {
        erhe::scene::Scene&                        scene    = scene_root.get_scene();
        const erhe::property::Dependency_property& property = erhe::scene::Scene::sequence_property.get();
        compound.operations.push_back(
            std::make_shared<Property_set_operation>(
                scene.shared_from_this(), property, scene.read_local_state(property),
                erhe::property::Local_state{erhe::property::make_object_reference(property.get_type(), sequence)}
            )
        );
    }
    return std::make_shared<Compound_operation>(std::move(compound));
}

auto get_sequences(const Scene_root& scene_root) -> std::vector<std::shared_ptr<erhe::scene::Animation_sequence>>
{
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    if (!library) {
        return {};
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
    return library->get_all<erhe::scene::Animation_sequence>();
}

namespace {

[[nodiscard]] auto places(const erhe::scene::Animation_sequence& sequence, const erhe::scene::Animation& animation) -> bool
{
    const std::vector<erhe::scene::Animation_clip>& clips = sequence.get_arrangement().clips;
    return std::any_of(
        clips.begin(), clips.end(),
        [&animation](const erhe::scene::Animation_clip& clip) -> bool { return clip.animation.lock().get() == &animation; }
    );
}

[[nodiscard]] auto is_at_or_below(const erhe::Hierarchy& item, const erhe::Hierarchy& root) -> bool
{
    std::shared_ptr<erhe::Hierarchy> parent = item.get_parent().lock();
    const erhe::Hierarchy*           at     = &item;
    while ((at != nullptr) && (at != &root)) {
        at     = parent.get();
        parent = parent ? parent->get_parent().lock() : std::shared_ptr<erhe::Hierarchy>{};
    }
    return at == &root;
}

void append_release_of_item(Scene_root& scene_root, const erhe::Hierarchy& item, std::vector<std::shared_ptr<Operation>>& out_operations)
{
    const erhe::scene::Animation* const animation = dynamic_cast<const erhe::scene::Animation*>(&item);
    if (animation != nullptr) {
        for (const std::shared_ptr<erhe::scene::Animation_sequence>& sequence : get_sequences(scene_root)) {
            if (!places(*sequence, *animation)) {
                continue;
            }
            out_operations.push_back(
                std::make_shared<Sequence_edit_operation>(
                    "Clear the clips of a removed animation", sequence,
                    [animation](Sequence_edit& edit) -> std::string {
                        for (erhe::scene::Animation_clip& clip : edit.arrangement.clips) {
                            if (clip.animation.lock().get() == animation) {
                                clip.animation.reset();
                            }
                        }
                        return {};
                    }
                )
            );
        }
        return;
    }
    erhe::scene::Scene& scene = scene_root.get_scene();
    if (scene.get_value(erhe::scene::Scene::sequence_property).object.lock().get() == static_cast<const erhe::property::Dependency_object*>(&item)) {
        const erhe::property::Dependency_property& property = erhe::scene::Scene::sequence_property.get();
        out_operations.push_back(std::make_shared<Property_set_operation>(scene.shared_from_this(), property, scene.read_local_state(property), std::nullopt));
    }
}

[[nodiscard]] auto get_sequence_move_refusal(const erhe::Hierarchy& item, const erhe::Hierarchy& moved, const Scene_root& to) -> std::string
{
    const erhe::scene::Animation_sequence* const sequence = dynamic_cast<const erhe::scene::Animation_sequence*>(&item);
    const Scene_root* const                      from     = dynamic_cast<const Scene_root*>(item.get_item_host());
    if (sequence != nullptr) {
        for (const erhe::scene::Animation_clip& clip : sequence->get_arrangement().clips) {
            const std::shared_ptr<erhe::scene::Animation> animation = clip.animation.lock();
            if (animation && (animation->get_item_host() != static_cast<const erhe::Item_host*>(&to)) && !is_at_or_below(*animation, moved)) {
                return fmt::format("the sequence '{}' places '{}', which is not in the scene '{}'", sequence->get_name(), animation->get_name(), to.get_name());
            }
        }
        if ((from != nullptr) && (from->get_scene_animation().get_sequence().get() == sequence)) {
            return fmt::format("'{}' is the sequence of the scene '{}'", sequence->get_name(), from->get_name());
        }
    }
    const erhe::scene::Animation* const animation = dynamic_cast<const erhe::scene::Animation*>(&item);
    if ((animation != nullptr) && (from != nullptr)) {
        for (const std::shared_ptr<erhe::scene::Animation_sequence>& placing : get_sequences(*from)) {
            if (places(*placing, *animation) && !is_at_or_below(*placing, moved)) {
                return fmt::format("the sequence '{}' of the scene '{}' places '{}'", placing->get_name(), from->get_name(), animation->get_name());
            }
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item.get_children()) {
        std::string refusal = get_sequence_move_refusal(*child, moved, to);
        if (!refusal.empty()) {
            return refusal;
        }
    }
    return {};
}

} // anonymous namespace

Accept_pasted_sequences_operation::Accept_pasted_sequences_operation(const std::vector<std::shared_ptr<erhe::Hierarchy>>& items)
    : m_items{items}
{
    set_description(fmt::format("[{}] Accept the sequences of {} pasted items", get_serial(), m_items.size()));
}

void Accept_pasted_sequences_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());
    std::string notice;
    for (const std::shared_ptr<erhe::Hierarchy>& item : m_items) {
        item->for_each<erhe::scene::Animation_sequence>(
            [&notice](erhe::scene::Animation_sequence& sequence) -> bool {
                std::string text;
                for (const std::string& refusal : sequence.set_accepted_arrangement(erhe::scene::Animation_arrangement{sequence.get_arrangement()})) {
                    text += fmt::format("{}{}", text.empty() ? "" : "; ", refusal);
                }
                if (!text.empty()) {
                    notice += fmt::format("{}'{}' comes without the clips it may not have: {}", notice.empty() ? "" : ". ", sequence.get_name(), text);
                }
                return true;
            }
        );
    }
    if (!notice.empty()) {
        context.operation_stack->note_refusal(notice);
    }
}

void Accept_pasted_sequences_operation::undo(App_context&)
{
    log_operations->trace("Op Undo {}", describe());
}

void append_sequence_release_operations(const erhe::Hierarchy& item, const Removed_subtree subtree, std::vector<std::shared_ptr<Operation>>& out_operations)
{
    Scene_root* const scene_root = dynamic_cast<Scene_root*>(item.get_item_host());
    if (scene_root == nullptr) {
        return;
    }
    append_release_of_item(*scene_root, item, out_operations);
    if (subtree == Removed_subtree::item) {
        return;
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item.get_children()) {
        append_sequence_release_operations(*child, subtree, out_operations);
    }
}

auto get_sequence_move_refusal(const erhe::Hierarchy& item, const Scene_root& to) -> std::string
{
    return get_sequence_move_refusal(item, item, to);
}

}
