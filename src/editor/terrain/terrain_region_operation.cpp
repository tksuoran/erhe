#include "terrain/terrain_region_operation.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_settings.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <optional>
#include <string>

namespace editor {

Terrain_region_operation::Terrain_region_operation(
    const std::shared_ptr<Terrain>&   terrain,
    const glm::ivec2                  region,
    const Terrain_region_change       change,
    const erhe::terrain::Region_fill& fill
)
    : m_terrain{terrain}
    , m_region {region}
    , m_change {change}
    , m_fill   {fill}
{
    set_description(
        fmt::format(
            "[{}] Terrain {} region ({}, {}) of {}",
            get_serial(), (change == Terrain_region_change::add) ? "add" : "remove", region.x, region.y, terrain->get_name()
        )
    );
}

void Terrain_region_operation::insert(App_context& context)
{
    if (m_heights) {
        m_terrain->insert_region(m_region, std::move(m_heights));
    } else {
        m_terrain->add_region(m_region, m_fill);
    }
    // The region's samples and their neighbours: chunks across the borders change quads and normals.
    const erhe::terrain::Sample_rectangle samples = m_terrain->get_data().get_region_sample_rectangle(m_region);
    static_cast<void>(m_terrain->update_chunks(context, std::span<const erhe::terrain::Sample_rectangle>{&samples, 1}));
    notify_regions_changed(context);
}

void Terrain_region_operation::remove(App_context& context)
{
    m_heights = m_terrain->remove_region(m_region);
    ERHE_VERIFY(m_heights);
    const erhe::terrain::Sample_rectangle samples = m_terrain->get_data().get_region_sample_rectangle(m_region);
    static_cast<void>(m_terrain->update_chunks(context, std::span<const erhe::terrain::Sample_rectangle>{&samples, 1}));
    notify_regions_changed(context);
}

void Terrain_region_operation::notify_regions_changed(App_context& context)
{
    if (context.app_message_bus != nullptr) {
        context.app_message_bus->terrain_regions_changed.send_message(Terrain_regions_changed_message{.terrain_id = m_terrain->get_id()});
    }
}

void Terrain_region_operation::execute(App_context& context)
{
    if (!m_executed) {
        // A queued operation runs later than the click that made it: the terrain may have left its scene or changed.
        if (find_terrain_system(*m_terrain) == nullptr) {
            set_refused(fmt::format("terrain '{}' is not in a scene", m_terrain->get_name()));
            return;
        }
        const std::optional<std::string> refusal = (m_change == Terrain_region_change::add)
            ? terrain_region_add_refusal(*m_terrain, m_region, m_fill)
            : terrain_region_remove_refusal(*m_terrain, m_region);
        if (refusal.has_value()) {
            set_refused(refusal.value());
            return;
        }
        m_executed = true;
    }
    if (m_change == Terrain_region_change::add) {
        insert(context);
    } else {
        remove(context);
    }
    log_terrain->info("{}: {} regions, {} chunks", describe(), m_terrain->get_data().get_region_count(), m_terrain->get_chunks().size());
}

void Terrain_region_operation::undo(App_context& context)
{
    if (m_change == Terrain_region_change::add) {
        remove(context);
    } else {
        insert(context);
    }
}

void Terrain_region_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
}

Terrain_surface_operation::Terrain_surface_operation(const std::shared_ptr<Terrain>& terrain, const Terrain_surface& before, const Terrain_surface& after)
    : m_terrain{terrain}
    , m_before {before}
    , m_after  {after}
{
    set_description(
        fmt::format(
            "[{}] Terrain surface (snow height {} -> {}, checker cells {} -> {}) of {}",
            get_serial(), before.snow_height, after.snow_height, before.checker_cells, after.checker_cells, terrain->get_name()
        )
    );
}

void Terrain_surface_operation::execute(App_context& context)
{
    if (find_terrain_system(*m_terrain) == nullptr) {
        set_refused(fmt::format("terrain '{}' is not in a scene", m_terrain->get_name()));
        return;
    }
    m_terrain->set_surface(context, m_after);
}

void Terrain_surface_operation::undo(App_context& context)
{
    m_terrain->set_surface(context, m_before);
}

void Terrain_surface_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
}

} // namespace editor
