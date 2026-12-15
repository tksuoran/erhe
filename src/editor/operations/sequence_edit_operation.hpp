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

// Changes the arrangement, or returns why it does not.
using Sequence_edit_function = std::function<std::string(Sequence_edit& edit)>;

// The undoable edit of the tracks and clips of a sequence (doc/editor/operations.md "Sequence edits"). The first execute
// runs the function on the arrangement the sequence has then, so edits queued in one frame build on each other, and keeps
// the snapshots before and after. It refuses itself when the function does or when the sequence refuses the result.
// A caller inside the ImGui iteration may execute it at once and queue it then: an applied edit is not applied again.
class Sequence_edit_operation : public Operation
{
public:
    Sequence_edit_operation(std::string_view label, const std::shared_ptr<erhe::scene::Animation_sequence>& sequence, Sequence_edit_function edit);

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
    bool                                             m_is_applied{false};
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
