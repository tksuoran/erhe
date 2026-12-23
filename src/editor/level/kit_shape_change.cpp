#include "level/kit_shape_change.hpp"

#include "app_context.hpp"
#include "level/kit_shape_edits.hpp"
#include "level/level_kits.hpp"

#include <fmt/format.h>

#include <utility>

namespace editor {

Kit_shape_change_operation::Kit_shape_change_operation(const std::string& id, Kit_shape_state&& before, Kit_shape_state&& after)
    : m_id    {id}
    , m_before{std::move(before)}
    , m_after {std::move(after)}
{
    set_description(fmt::format("[{}] Kit shape {} changed", get_serial(), id));
}

Kit_shape_change_operation::~Kit_shape_change_operation() noexcept = default;

void Kit_shape_change_operation::execute(App_context& context)
{
    context.level_kits->get_shape_edits().put_in_use(m_id, m_after);
    if (!std::exchange(m_recorded, true)) {
        const bool is_changed = m_after.version && (!m_before.version || (m_before.version->mesh_revision != m_after.version->mesh_revision));
        if (is_changed) {
            context.level_kits->follow_shape_pieces(m_id, m_follow);
        }
        return;
    }
    for (const std::shared_ptr<Operation>& operation : m_follow) {
        operation->execute(context);
    }
}

void Kit_shape_change_operation::undo(App_context& context)
{
    for (auto i = m_follow.rbegin(), end = m_follow.rend(); i != end; ++i) {
        (*i)->undo(context);
    }
    context.level_kits->get_shape_edits().put_in_use(m_id, m_before);
}

void Kit_shape_change_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    for (const std::shared_ptr<Operation>& operation : m_follow) {
        operation->collect_item_references(out_items);
    }
}

} // namespace editor
