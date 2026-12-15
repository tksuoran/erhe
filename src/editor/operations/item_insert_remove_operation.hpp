#pragma once

#include "operations/operation.hpp"

#include "erhe_scene/node.hpp"
#include "erhe_verify/verify.hpp"

namespace editor {

class Item_parent_change_operation;

// The transform an insert's first execute keeps; a redo always keeps the local transform.
enum class Item_insert_transform : unsigned int {
    keep_world = 0, // the world transform the caller placed the detached item at
    keep_local      // the local transform the caller gave the detached item (its place under the parent)
};

// What a remove does with the item's children: promote them to its parent, or take them along.
enum class Item_remove_children : unsigned int {
    promote = 0,
    keep        // the item leaves with its subtree intact (a terrain and its parts)
};

class Item_insert_remove_operation : public Operation
{
public:
    enum class Mode : unsigned int {
        insert = 0,
        remove
    };

    [[nodiscard]] static auto inverse(const Mode mode) -> Mode
    {
        switch (mode) {
            //using enum Mode;
            case Mode::insert: return Mode::remove;
            case Mode::remove: return Mode::insert;
            default: {
                ERHE_FATAL("Bad Item_insert_remove_operation::Mode %04x", static_cast<unsigned int>(mode));
                // unreachable return Mode::insert;
            }
        }
    }

    class Parameters
    {
    public:
        App_context&                     context;
        std::shared_ptr<erhe::Hierarchy> item;
        std::shared_ptr<erhe::Hierarchy> parent;
        Mode                             mode;
        std::size_t                      index_in_parent = 0;
        Item_insert_transform            first_insert    = Item_insert_transform::keep_world;
        Item_remove_children             children        = Item_remove_children::promote;
    };

    explicit Item_insert_remove_operation(const Parameters& parameters);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    // R5.4: the retained subtree's mesh primitives pin their materials for
    // as long as this operation is recorded (most visibly a DELETED node
    // kept for undo); report them so container unload refuses via the
    // undo/redo-history label instead of unloading under a live pin.
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    void undo_in_scene(App_context& context); // holds the scene's lock
    void on_materials_changed(App_context& context) const;
    // Step 41: the kit piece rows are read again when a node comes into the scene.
    void queue_kit_piece_rows_refresh(App_context& context) const;

    Mode                                                       m_mode;
    std::shared_ptr<erhe::Hierarchy>                           m_item         {};
    std::shared_ptr<erhe::Hierarchy>                           m_before_parent{};
    std::shared_ptr<erhe::Hierarchy>                           m_after_parent {};
    std::vector<std::shared_ptr<Item_parent_change_operation>> m_parent_changes;
    std::vector<std::shared_ptr<Operation>>                    m_sequence_releases; // of a removed animation or sequence
    std::size_t                                                m_index_in_parent{};
    std::size_t                                                m_index_in_parent_insert{};
    bool                                                       m_inserted_once{false};
    Item_insert_transform                                      m_first_insert{Item_insert_transform::keep_world};
    Item_remove_children                                       m_children{Item_remove_children::promote};

    erhe::Item_host*                              m_scene_host{nullptr};
    std::vector<std::shared_ptr<erhe::Item_base>> m_selection_before;
    std::vector<std::shared_ptr<erhe::Item_base>> m_selection_after;
    // Restoring the selection vector no longer implies the active item, so
    // it is snapshotted beside it (doc/editor/active_item.md D2). Weak, so a
    // recorded operation never keeps an item alive on its own.
    std::weak_ptr<erhe::Item_base>                m_active_item_before;
    std::weak_ptr<erhe::Item_base>                m_active_item_after;
};

}
