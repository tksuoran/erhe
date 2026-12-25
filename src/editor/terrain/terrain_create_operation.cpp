#include "terrain/terrain_create_operation.hpp"
#include "terrain/terrain.hpp"

#include "editor_log.hpp"

#include <fmt/format.h>

#include <limits>

namespace editor {

Terrain_create_operation::Terrain_create_operation(
    App_context&                            context,
    const std::shared_ptr<Terrain>&         terrain,
    const std::shared_ptr<erhe::Hierarchy>& parent
)
    : m_terrain{terrain}
    , m_insert{
        Item_insert_remove_operation::Parameters{
            .context         = context,
            .item            = terrain,
            .parent          = parent,
            .mode            = Item_insert_remove_operation::Mode::insert,
            .index_in_parent = std::numeric_limits<std::size_t>::max()
        }
    }
{
    set_description(fmt::format("[{}] Terrain create {}", get_serial(), terrain->get_name()));
}

void Terrain_create_operation::execute(App_context& context)
{
    m_insert.execute(context);
    if (m_insert.is_refused()) {
        set_refused(m_insert.get_error());
        return;
    }
    // The chunks are derived from the heights and stay children of the item across undo and redo.
    if (m_terrain->get_chunks().empty()) {
        m_terrain->update_all_chunks(context);
        static_cast<void>(m_terrain->update_collision(context));
    }
    log_terrain->info("Terrain '{}' inserted with {} chunks", m_terrain->get_name(), m_terrain->get_chunks().size());
}

void Terrain_create_operation::undo(App_context& context)
{
    m_insert.undo(context);
}

void Terrain_create_operation::clear_refusal()
{
    Operation::clear_refusal();
    m_insert.clear_refusal();
}

void Terrain_create_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    m_insert.collect_item_references(out_items);
}

} // namespace editor
