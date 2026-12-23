#include "operations/item_insert_remove_operation.hpp"
#include "editor_item_bits.hpp"
#include "operations/exclusivity_refusal.hpp"
#include "operations/item_parent_change_operation.hpp"
#include "operations/sequence_edit_operation.hpp"
#include "erhe_item/item_host.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "assets/asset_manager.hpp"
#include "editor_log.hpp"
#include "level/level_kits.hpp"
#include "tools/selection_tool.hpp"

#include "erhe_primitive/material.hpp"
#include "erhe_scene/mesh.hpp"

#include <sstream>

namespace editor {

namespace {

// Announces the subtree that is leaving the scene, so editor parts drop their
// cached references to it (doc/editor/import_undo_reference_clearing.md). Scene nodes
// have no editor-level detach hook, so the removing operation reports them.
//
// Must be called with the subtree in its final shape - immediately around the
// set_parent() that orphans it. In Mode::remove, execute() first promotes the
// non-bone-proxy children to the grandparent, so a walk taken any earlier
// would announce nodes that are still in the scene and make every subscriber
// drop a live node.
void note_subtree_removed(App_context& context, const std::shared_ptr<erhe::Hierarchy>& item)
{
    if ((context.asset_manager == nullptr) || !item) {
        return;
    }
    context.asset_manager->note_item_detached(item);
    for (const std::shared_ptr<erhe::Hierarchy>& child : item->get_children()) {
        note_subtree_removed(context, child);
    }
}

// The subtree coming (back) into a scene: a removal noted earlier in the same frame is not announced. An item that
// ends up in no scene (under a detached parent) keeps its note.
void note_subtree_attached(App_context& context, const std::shared_ptr<erhe::Hierarchy>& item)
{
    if ((context.asset_manager == nullptr) || !item || (item->get_item_host() == nullptr)) {
        return;
    }
    context.asset_manager->note_item_attached(item.get());
    for (const std::shared_ptr<erhe::Hierarchy>& child : item->get_children()) {
        note_subtree_attached(context, child);
    }
}

[[nodiscard]] auto is_in_subtree(const std::shared_ptr<erhe::Item_base>& item, const std::shared_ptr<erhe::Hierarchy>& root) -> bool
{
    std::shared_ptr<erhe::Hierarchy> node = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
    while (node) {
        if (node == root) {
            return true;
        }
        node = node->get_parent().lock();
    }
    return false;
}

// Keeps the local transform; Xformable::set_parent would re-derive it through the parent inverse.
void reattach_keeping_local_transform(
    const std::shared_ptr<erhe::Hierarchy>& item,
    const std::shared_ptr<erhe::Hierarchy>& parent,
    const std::size_t                       index_in_parent
)
{
    item->erhe::Hierarchy::set_parent(parent, index_in_parent);
}

} // anonymous namespace

auto c_str(Item_insert_remove_operation::Mode mode) -> const char*
{
    switch (mode) {
        //using enum Mode;
        case Item_insert_remove_operation::Mode::insert: return "Item_insert";
        case Item_insert_remove_operation::Mode::remove: return "Item_remove";
        default: return "?";
    }
}

Item_insert_remove_operation::Item_insert_remove_operation(const Parameters& parameters)
    : m_mode{parameters.mode}
{
    auto& selection = *parameters.context.selection;
    m_item                   = parameters.item,
    m_selection_before       = selection.get_selected_items();
    m_active_item_before     = selection.get_active_item();
    m_index_in_parent_insert = parameters.index_in_parent;
    m_first_insert           = parameters.first_insert;
    m_children               = parameters.children;

    if (parameters.mode == Mode::insert) {
        m_after_parent = parameters.parent;
    }

    if (parameters.mode == Mode::remove) {
        m_after_parent = std::shared_ptr<erhe::scene::Node>{};

        const auto& children = parameters.item->get_children();
        const auto parent = parameters.item->get_parent().lock();
        if (m_children == Item_remove_children::promote) {
            for (const auto& child : children) {
                // Editor-generated bone proxies are not content and must not be
                // recorded: Bone_visualization detaches them when their skin
                // unregisters, so a recorded parent change would replay against a
                // proxy that is no longer where the record says (undo's parent
                // VERIFY), and undo would resurrect a proxy next to the fresh one
                // the re-registered skin creates. Selection::delete_items skips
                // them the same way.
                if ((child->get_flag_bits() & editor::Editor_item_flags::bone_proxy) != 0) {
                    continue;
                }
                m_parent_changes.push_back(
                    std::make_shared<Item_parent_change_operation>(
                        parent,
                        child,
                        std::shared_ptr<erhe::Hierarchy>{},
                        std::shared_ptr<erhe::Hierarchy>{}
                    )
                );
            }
        }

        log_operations->trace("selection size = {}", m_selection_after.size());
    }

    ERHE_VERIFY(m_item);
    bool before_parent = m_before_parent.operator bool();
    bool after_parent  = m_after_parent.operator bool();
    const erhe::Hierarchy* parent = before_parent ? m_before_parent.get() : m_after_parent.get();
    std::stringstream ss;
    bool first = true;
    for (const std::shared_ptr<Item_parent_change_operation>& op : m_parent_changes) {
        if (!first) {
            ss << ", ";
        }
        ss << op->describe();
    }

    set_description(
        fmt::format(
            "[{}] {} {}, {}{}, {} parent changes: {}",
            get_serial(),
            c_str(m_mode),
            m_item->get_name(),
            before_parent ? "before parent = " : after_parent ? "after parent = " : "no parent",
            (parent != nullptr) ? parent->get_name() : "",
            m_parent_changes.size(),
            ss.str()
        )
    );
}

void Item_insert_remove_operation::on_materials_changed(App_context& context) const
{
    // A material entering or leaving a content library changes which kit layout items read.
    if (context.level_kits == nullptr) {
        return;
    }
    bool has_material = false;
    m_item->for_each<erhe::primitive::Material>( // a Scope takes its materials along
        [&has_material](erhe::primitive::Material&) {
            has_material = true;
            return false;
        }
    );
    if (has_material) {
        context.level_kits->on_scene_materials_changed();
    }
}

void Item_insert_remove_operation::queue_kit_piece_rows_refresh(App_context& context) const
{
    if ((context.app_message_bus != nullptr) && (dynamic_cast<const erhe::scene::Node*>(m_item.get()) != nullptr)) {
        context.app_message_bus->kit_piece_connectors_changed.queue_message(Kit_piece_connectors_changed_message{});
    }
}

void Item_insert_remove_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());

    if (m_mode == Mode::insert) {
        std::string refusal = get_parent_change_refusal(context, *m_item, m_after_parent.get());
        if (!refusal.empty()) {
            set_refused(std::move(refusal));
            return;
        }
    } else {
        m_sequence_releases.clear();
        append_sequence_release_operations(
            *m_item, (m_children == Item_remove_children::keep) ? Removed_subtree::item_and_children : Removed_subtree::item, m_sequence_releases
        );
        for (const std::shared_ptr<Operation>& release : m_sequence_releases) {
            release->execute(context);
        }
    }

    erhe::Item_host_lock_guard scene_lock{m_item.get()};

    if (m_mode == Mode::remove) {
        m_before_parent = m_item->get_parent().lock();
        m_index_in_parent = m_item->get_index_in_parent();

        const auto& children = m_item->get_children();
        m_parent_changes.clear();
        if (m_children == Item_remove_children::promote) {
            for (const auto& child : children) {
                // See the constructor: bone proxies are never recorded.
                if ((child->get_flag_bits() & editor::Editor_item_flags::bone_proxy) != 0) {
                    continue;
                }
                log_operations->trace("  child -> parent {}", child->get_name(), m_before_parent->get_name());
                m_parent_changes.push_back(
                    std::make_shared<Item_parent_change_operation>(
                        m_before_parent,
                        child,
                        std::shared_ptr<erhe::Hierarchy>{},
                        std::shared_ptr<erhe::Hierarchy>{}
                    )
                );
            }
        }
    } else {
        m_index_in_parent = m_index_in_parent_insert;
    }

    for (auto& child_parent_change : m_parent_changes) {
        child_parent_change->execute(context);
    }

    if (m_mode == Mode::remove) {
        // What is left under m_item (all of it in keep mode, nothing promoted) actually leaves the scene.
        note_subtree_removed(context, m_item);
    }

    const bool first_insert = (m_mode == Mode::insert) && !m_inserted_once;
    if ((m_mode == Mode::insert) && (m_inserted_once || (m_first_insert == Item_insert_transform::keep_local))) {
        // A redo (the item kept the local transform the first insert gave it), or a first insert asked to keep it.
        reattach_keeping_local_transform(m_item, m_after_parent, m_index_in_parent);
    } else {
        // The first insert keeps the world transform the caller placed the
        // detached item at.
        m_item->set_parent(m_after_parent, m_index_in_parent);
    }
    if (m_mode == Mode::insert) {
        note_subtree_attached(context, m_item);
        m_inserted_once = true;
        // A kit piece's Attached row names its target, which may be the node coming (back) into the scene.
        queue_kit_piece_rows_refresh(context);
        if (context.level_kits != nullptr) {
            context.level_kits->on_item_restored(m_item);
        }
    }
    on_materials_changed(context);

    if (first_insert) {
        // An insert leaves the selection as the operations before it in the entry made it; a redo gives that back.
        m_selection_after   = context.selection->get_selected_items();
        m_active_item_after = context.selection->get_active_item();
        return;
    }

    if (m_mode == Mode::remove) {
        // The selection as it is now, less what left the scene (an unselected removal keeps it).
        const Selection& selection = *context.selection;
        m_selection_after.clear();
        for (const std::shared_ptr<erhe::Item_base>& selected : selection.get_selected_items()) {
            if (!is_in_subtree(selected, m_item)) {
                m_selection_after.push_back(selected);
            }
        }
        const std::shared_ptr<erhe::Item_base> active = selection.get_active_item();
        m_active_item_after = is_in_subtree(active, m_item) ? std::shared_ptr<erhe::Item_base>{} : active;
    }

    context.selection->set_selection(m_selection_after, m_active_item_after.lock());
}

void Item_insert_remove_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo {}", describe());
    undo_in_scene(context);
    for (std::vector<std::shared_ptr<Operation>>::const_reverse_iterator i = m_sequence_releases.rbegin(), end = m_sequence_releases.rend(); i != end; ++i) {
        (*i)->undo(context);
    }
}

void Item_insert_remove_operation::undo_in_scene(App_context& context)
{
    erhe::Item_host_lock_guard scene_lock{m_item.get()};

    if (m_mode == Mode::remove) {
        m_after_parent = m_item->get_parent().lock();
    }
    if (m_mode == Mode::insert) {
        // Undoing an insert removes the item: announce the subtree as it
        // stands now. m_parent_changes is empty for an insert, so the shape
        // does not change under the loop below.
        note_subtree_removed(context, m_item);
    }

    if (m_mode == Mode::remove) {
        reattach_keeping_local_transform(m_item, m_before_parent, m_index_in_parent);
        note_subtree_attached(context, m_item);
    } else {
        m_item->set_parent(m_before_parent, m_index_in_parent);
    }

    for (auto i = rbegin(m_parent_changes), end = rend(m_parent_changes); i < end; ++i) {
        auto& child_parent_change = *i;
        child_parent_change->undo(context);
    }
    if (m_mode == Mode::remove) {
        queue_kit_piece_rows_refresh(context);
        if (context.level_kits != nullptr) {
            context.level_kits->on_item_restored(m_item);
        }
    }
    on_materials_changed(context);

    context.selection->set_selection(m_selection_before, m_active_item_before.lock());
}

namespace {

void collect_subtree_references(const std::shared_ptr<erhe::Hierarchy>& hierarchy, std::unordered_set<const erhe::Item_base*>& out_items)
{
    if (!hierarchy) {
        return;
    }
    // The retained prims themselves: a content-library resource is a prim
    // (doc/erhe/usd_compatibility_design.md U4), so a removed material kept for undo
    // must make its container's unload refuse the same way a mesh's material
    // does.
    out_items.insert(hierarchy.get());
    const std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(hierarchy);
    if (mesh) {
        for (const erhe::scene::Mesh_primitive& primitive : mesh->get_primitives()) {
            if (primitive.material) {
                out_items.insert(primitive.material.get());
            }
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : hierarchy->get_children()) {
        collect_subtree_references(child, out_items);
    }
}

}

void Item_insert_remove_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    collect_subtree_references(m_item, out_items);
}

}

