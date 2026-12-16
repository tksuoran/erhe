#pragma once

#include "operations/operation.hpp"

#include "erhe_scene/animation_sequence.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe {
    class Hierarchy;
}

namespace editor {

class Scene_root;

// What an edit function changes. Clips stay in placement order and new ones go last.
class Sequence_edit
{
public:
    // Takes the clip out and notes its index.
    void remove_clip(std::size_t clip_index);

    erhe::scene::Animation_arrangement arrangement;
    std::vector<std::size_t>           removed_clips; // indices before the edit, ascending
};

// Gives the sequence the arrangement and moves the edit clip of its player and the selection of the Timeline window with the
// clips taken out and then put in. Returns why the sequence refuses it, nothing is changed then.
[[nodiscard]] auto replace_arrangement(
    App_context&                             context,
    erhe::scene::Animation_sequence&         sequence,
    erhe::scene::Animation_arrangement       arrangement,
    std::span<const std::size_t>             removed_clips,
    std::span<const std::size_t>             added_clips
) -> std::string;

// Changes the arrangement, or returns why it does not.
using Sequence_edit_function = std::function<std::string(Sequence_edit& edit)>;

// The undoable edit of the tracks and clips of a sequence (doc/editor/operations.md "Sequence edits"). The first execute
// runs the function on the arrangement the sequence has then, so edits queued in one frame build on each other, and keeps
// the snapshots before and after. It refuses itself when the function does or when the sequence refuses the result.
class Sequence_edit_operation : public Operation
{
public:
    Sequence_edit_operation(std::string_view label, const std::shared_ptr<erhe::scene::Animation_sequence>& sequence, Sequence_edit_function edit);

    // An edit the sequence has already (Sequence_live_edit): `before` is the arrangement without it, whose clips lead the
    // present ones. The first execute changes nothing.
    Sequence_edit_operation(std::string_view label, const std::shared_ptr<erhe::scene::Animation_sequence>& sequence, erhe::scene::Animation_arrangement before);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    [[nodiscard]] auto apply(
        App_context&                              context,
        const erhe::scene::Animation_arrangement& arrangement,
        std::span<const std::size_t>              removed_clips,
        std::span<const std::size_t>              added_clips
    ) const -> std::string;

    std::shared_ptr<erhe::scene::Animation_sequence> m_sequence;
    Sequence_edit_function                           m_edit; // empty once it has run
    bool                                             m_is_applied{false}; // the sequence has m_after before the first execute
    erhe::scene::Animation_arrangement               m_before;
    erhe::scene::Animation_arrangement               m_after;
    std::vector<std::size_t>                         m_removed_clips; // indices in m_before
    std::vector<std::size_t>                         m_added_clips;   // indices in m_after
};

// The entry that brings a new sequence into the scene, under `parent` or in the kind's scope when that is null; a scene
// that names no sequence names this one.
[[nodiscard]] auto make_sequence_insert_operation(
    App_context&                                            context,
    Scene_root&                                             scene_root,
    const std::shared_ptr<erhe::scene::Animation_sequence>& sequence,
    const std::shared_ptr<erhe::Hierarchy>&                 parent
) -> std::shared_ptr<Operation>;

// The sequences of the scene's content library. Copied under the library's mutex.
[[nodiscard]] auto get_sequences(const Scene_root& scene_root) -> std::vector<std::shared_ptr<erhe::scene::Animation_sequence>>;

// The first operation of a paste: the channels of the placed animations may have changed since the sequences at and below
// the items were copied, so each keeps, in order, the clips that may join the ones before them. One notice names the rest.
class Accept_pasted_sequences_operation : public Operation
{
public:
    explicit Accept_pasted_sequences_operation(const std::vector<std::shared_ptr<erhe::Hierarchy>>& items);

    // Implements Operation; the undo of the paste takes the items out.
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    std::vector<std::shared_ptr<erhe::Hierarchy>> m_items;
};

// What lets go of the items that a removal is about to take out of their scene, since the undo stack keeps them alive:
// the clips of an animation lose their reference, and Scene.sequence a sequence that goes. Executed before the removal
// and undone after its undo. `subtree`: whether the children of the item leave with it.
enum class Removed_subtree : unsigned int {
    item = 0,
    item_and_children
};
void append_sequence_release_operations(const erhe::Hierarchy& item, Removed_subtree subtree, std::vector<std::shared_ptr<Operation>>& out_operations);

// Why the item, which is of another scene or of none, may not enter the scene: a sequence places animations of its own
// scene only. Empty when it may. Asked through get_scene_exclusivity_refusal().
[[nodiscard]] auto get_sequence_move_refusal(const erhe::Hierarchy& item, const Scene_root& to) -> std::string;

}
