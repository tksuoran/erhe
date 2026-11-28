#include "terrain/terrain_stroke_operation.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <span>

namespace editor {

Terrain_stroke_operation::Terrain_stroke_operation(
    const std::shared_ptr<Terrain>&      terrain,
    erhe::terrain::Stroke_record&&       record,
    const erhe::terrain::Brush_operation operation,
    const Terrain_stroke_application     application
)
    : m_terrain    {terrain}
    , m_record     {std::move(record)}
    , m_application{application}
{
    ERHE_VERIFY(m_record.is_finished() && !m_record.is_empty());
    set_description(
        fmt::format("[{}] Terrain stroke {} of {}: {} tiles", get_serial(), c_str(operation), terrain->get_name(), m_record.get_tile_count())
    );
}

void Terrain_stroke_operation::execute(App_context& context)
{
    if (m_application == Terrain_stroke_application::applied_live) {
        m_application = Terrain_stroke_application::not_applied;
        return;
    }
    if (find_terrain_system(*m_terrain) == nullptr) {
        set_refused(fmt::format("terrain '{}' is not in a scene", m_terrain->get_name()));
        return;
    }
    m_record.apply_after(m_terrain->get_data(), m_rectangles);
    static_cast<void>(m_terrain->update_chunks(context, std::span<const erhe::terrain::Sample_rectangle>{m_rectangles}));
    static_cast<void>(m_terrain->update_collision(context));
}

void Terrain_stroke_operation::undo(App_context& context)
{
    m_record.apply_before(m_terrain->get_data(), m_rectangles);
    static_cast<void>(m_terrain->update_chunks(context, std::span<const erhe::terrain::Sample_rectangle>{m_rectangles}));
    static_cast<void>(m_terrain->update_collision(context));
}

void Terrain_stroke_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
}

} // namespace editor
