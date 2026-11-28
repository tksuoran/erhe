#include "terrain/terrain_stroke_operation.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <span>

namespace editor {

Terrain_stroke_operation::Terrain_stroke_operation(
    const std::shared_ptr<Terrain>&  terrain,
    erhe::terrain::Stroke_record&&   record,
    const Terrain_operation          operation,
    const Terrain_stroke_application application
)
    : m_terrain    {terrain}
    , m_layer      {Terrain_layer::heights}
    , m_record     {std::move(record)}
    , m_application{application}
{
    ERHE_VERIFY(get_layer(operation) == m_layer);
    ERHE_VERIFY(m_record.is_finished() && !m_record.is_empty());
    set_description(
        fmt::format("[{}] Terrain stroke {} of {}: {} tiles", get_serial(), c_str(operation), terrain->get_name(), m_record.get_tile_count())
    );
}

Terrain_stroke_operation::Terrain_stroke_operation(
    const std::shared_ptr<Terrain>&        terrain,
    erhe::terrain::Surface_stroke_record&& record,
    const Terrain_operation                operation,
    const Terrain_stroke_application       application
)
    : m_terrain       {terrain}
    , m_layer         {Terrain_layer::surface}
    , m_surface_record{std::move(record)}
    , m_application   {application}
{
    ERHE_VERIFY(get_layer(operation) == m_layer);
    ERHE_VERIFY(m_surface_record.is_finished() && !m_surface_record.is_empty());
    set_description(
        fmt::format("[{}] Terrain stroke {} of {}: {} tiles", get_serial(), c_str(operation), terrain->get_name(), m_surface_record.get_tile_count())
    );
}

void Terrain_stroke_operation::apply(App_context& context, const Side side)
{
    erhe::terrain::Terrain_data& data = m_terrain->get_data();
    if (m_layer == Terrain_layer::heights) {
        if (side == Side::before) {
            m_record.apply_before(data, m_rectangles);
        } else {
            m_record.apply_after(data, m_rectangles);
        }
    } else {
        if (side == Side::before) {
            m_surface_record.apply_before(data, m_rectangles);
        } else {
            m_surface_record.apply_after(data, m_rectangles);
        }
    }
    static_cast<void>(m_terrain->update_layer_chunks(context, m_layer, std::span<const erhe::terrain::Sample_rectangle>{m_rectangles}));
    if (m_layer == Terrain_layer::heights) {
        static_cast<void>(m_terrain->update_collision(context));
    }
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
    apply(context, Side::after);
}

void Terrain_stroke_operation::undo(App_context& context)
{
    apply(context, Side::before);
}

void Terrain_stroke_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
}

} // namespace editor
