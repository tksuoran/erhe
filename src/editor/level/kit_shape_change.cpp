#include "level/kit_shape_change.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shape_edits.hpp"
#include "level/level_kits.hpp"

#include "erhe_file/file.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <utility>

namespace editor {

auto find_kit_shape_renames(const Kit_shape_version& before, const Kit_shape_version& after) -> Kit_shape_renames
{
    Kit_shape_renames renames;
    for (const Kit_shape_member_name& now : after.member_names) {
        const auto old = std::ranges::find_if(before.member_names, [&now](const Kit_shape_member_name& i) { return (i.kind == now.kind) && (i.node_key == now.node_key); });
        if ((old != before.member_names.end()) && (old->name != now.name)) {
            std::vector<Kit_rename>& list = (now.kind == Kit_shape_member_name::Kind::parameter) ? renames.parameters : renames.connectors;
            list.push_back(Kit_rename{.from = old->name, .to = now.name});
        }
    }
    // A slot has no node of its own: the one of a list that is new, in a list of as many.
    const std::vector<std::string>& old_slots = before.definition->material_slots;
    const std::vector<std::string>& new_slots = after .definition->material_slots;
    if (old_slots.size() == new_slots.size()) {
        const auto [old_slot, new_slot] = std::ranges::mismatch(old_slots, new_slots);
        if ((old_slot != old_slots.end()) && std::equal(old_slot + 1, old_slots.end(), new_slot + 1)) {
            renames.slots.push_back(Kit_rename{.from = *old_slot, .to = *new_slot});
        }
    }
    return renames;
}

Kit_record_change_operation::Kit_record_change_operation(std::vector<Change>&& changes)
    : m_changes{std::move(changes)}
{
    set_description(fmt::format("[{}] Kit shape records of {} nodes", get_serial(), m_changes.size()));
}

Kit_record_change_operation::~Kit_record_change_operation() noexcept = default;

void Kit_record_change_operation::apply(App_context& context, const Change& change, const std::optional<std::string>& text)
{
    erhe::Item_host* const item_host = change.node->get_item_host();
    if (item_host != nullptr) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};
        if (text.has_value()) {
            change.node->set_value(*change.property, text.value());
        } else {
            change.node->clear_value(*change.property);
        }
    }
    if (change.property == &Kit_layout::items_property) {
        context.app_message_bus->kit_layout_changed.queue_message(Kit_layout_changed_message{.node_id = change.node->get_id()});
    }
}

void Kit_record_change_operation::execute(App_context& context)
{
    for (const Change& change : m_changes) {
        apply(context, change, change.after);
    }
}

void Kit_record_change_operation::undo(App_context& context)
{
    for (const Change& change : m_changes) {
        apply(context, change, change.before);
    }
}

void Kit_record_change_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    for (const Change& change : m_changes) {
        out_items.insert(change.node.get());
    }
}

Kit_shape_change_operation::Kit_shape_change_operation(
    const std::string&                        id,
    Kit_shape_state&&                         before,
    Kit_shape_state&&                         after,
    Kit_shape_renames&&                       renames,
    std::vector<std::shared_ptr<Operation>>&& carry
)
    : m_id     {id}
    , m_before {std::move(before)}
    , m_after  {std::move(after)}
    , m_renames{std::move(renames)}
    , m_carry  {std::move(carry)}
{
    set_description(fmt::format("[{}] Kit shape {} changed", get_serial(), id));
}

Kit_shape_change_operation::~Kit_shape_change_operation() noexcept = default;

void Kit_shape_change_operation::execute(App_context& context)
{
    const auto carry = [this, &context]() {
        for (std::vector<std::shared_ptr<Operation>>::iterator i = m_carry.begin(); i != m_carry.end(); ) {
            (*i)->execute(context);
            if ((*i)->is_refused()) { // the piece keeps its body and its mesh
                log_scene->warn("Kit shape '{}': {} is refused: {}", m_id, (*i)->describe(), (*i)->get_error());
                i = m_carry.erase(i);
            } else {
                ++i;
            }
        }
    };
    context.level_kits->get_shape_edits().put_in_use(m_id, m_after, m_renames, carry);
    if (!std::exchange(m_recorded, true)) {
        const bool is_changed = m_after.version && (!m_before.version || (m_before.version->mesh_revision != m_after.version->mesh_revision));
        if (is_changed) {
            context.level_kits->follow_shape_pieces(m_id, m_follow);
        }
        return;
    }
    if (std::optional<std::string> refusal = execute_unless_refused(context, m_follow); refusal.has_value()) {
        put_back(context);
        set_refused(std::move(refusal.value()));
    }
}

void Kit_shape_change_operation::clear_refusal()
{
    Operation::clear_refusal();
    clear_refusals(m_carry);
    clear_refusals(m_follow);
}

void Kit_shape_change_operation::undo(App_context& context)
{
    undo_in_reverse(context, m_follow);
    put_back(context);
}

void Kit_shape_change_operation::put_back(App_context& context)
{
    const auto carry_back = [this, &context]() {
        undo_in_reverse(context, m_carry);
    };
    context.level_kits->get_shape_edits().put_in_use(m_id, m_before, m_renames.make_inverse(), carry_back);
}

void Kit_shape_change_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    for (const std::shared_ptr<Operation>& operation : m_carry) {
        operation->collect_item_references(out_items);
    }
    for (const std::shared_ptr<Operation>& operation : m_follow) {
        operation->collect_item_references(out_items);
    }
}

Kit_shape_delete_operation::Kit_shape_delete_operation(const std::string& id, const std::string& file, Kit_shape_state&& state)
    : m_id   {id}
    , m_file {file}
    , m_state{std::move(state)}
    , m_hold {std::make_shared<const bool>(true)}
{
    set_description(fmt::format("[{}] Kit shape {} deleted", get_serial(), id));
}

Kit_shape_delete_operation::~Kit_shape_delete_operation() noexcept = default;

void Kit_shape_delete_operation::execute(App_context& context)
{
    Kit_shape_edits&            edits = context.level_kits->get_shape_edits();
    const std::filesystem::path file  = erhe::file::from_string(m_file);
    std::error_code             error;
    m_deleted_file.clear();
    const bool is_there = std::filesystem::exists(file, error);
    if (is_there && !error) {
        const std::string deleted_file = edits.get_homes().find_deleted_file(m_id);
        if (!erhe::file::ensure_directory_exists(erhe::file::from_string(deleted_file).parent_path())) {
            set_refused(fmt::format("the directory '{}' cannot be made", edits.get_homes().get_deleted_directory()));
            return;
        }
        std::filesystem::rename(file, erhe::file::from_string(deleted_file), error);
        if (!error) {
            m_deleted_file = deleted_file;
        }
    }
    if (error) {
        set_refused(fmt::format("'{}' cannot be moved: {}", m_file, error.message()));
        return;
    }
    edits.take_out_of_use(m_id, m_hold);
    log_scene->info("Kit shape '{}' is deleted; its file is '{}'", m_id, m_deleted_file);
}

void Kit_shape_delete_operation::undo(App_context& context)
{
    Kit_shape_edits&            edits = context.level_kits->get_shape_edits();
    const std::filesystem::path file  = erhe::file::from_string(m_file);
    std::error_code             error;
    if (std::filesystem::exists(file, error)) {
        log_scene->warn("Kit shape '{}': there is a file '{}' again, which stays; the deleted one is '{}'", m_id, m_file, m_deleted_file);
    } else if (m_deleted_file.empty()) {
        edits.put_in_use(m_id, m_state);
        return;
    } else {
        std::filesystem::rename(erhe::file::from_string(m_deleted_file), file, error);
        if (error) {
            log_scene->error("Kit shape '{}' is back without its file: '{}' cannot be moved to '{}': {}", m_id, m_deleted_file, m_file, error.message());
        }
    }
    edits.put_in_use(m_id, m_state);
    edits.on_group_file_saved(m_file); // it is read again: it may be another one
}

auto Kit_shape_delete_operation::get_redo_refusal(App_context& context) const -> std::string
{
    const Kit_shape_edits& edits   = context.level_kits->get_shape_edits();
    std::string            refusal = edits.refuse_delete(m_id);
    return refusal.empty() ? edits.refuse_open_graph(m_id) : refusal;
}

} // namespace editor
