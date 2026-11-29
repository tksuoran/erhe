#include "terrain/terrain_region_operation.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_system.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"

#include "erhe_graphics/texture.hpp"
#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <chrono>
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
    static_cast<void>(m_terrain->update_collision(context));
    notify_regions_changed(context);
    find_terrain_system(*m_terrain)->on_navigation_content_changed(*m_terrain);
}

void Terrain_region_operation::remove(App_context& context)
{
    m_heights = m_terrain->remove_region(m_region);
    ERHE_VERIFY(m_heights);
    const erhe::terrain::Sample_rectangle samples = m_terrain->get_data().get_region_sample_rectangle(m_region);
    static_cast<void>(m_terrain->update_chunks(context, std::span<const erhe::terrain::Sample_rectangle>{&samples, 1}));
    static_cast<void>(m_terrain->update_collision(context));
    notify_regions_changed(context);
    find_terrain_system(*m_terrain)->on_navigation_content_changed(*m_terrain);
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
    // Generated texture coordinates stay and no longer fit the changed quads; a new region's samples have zero.
    m_replaced_freshness = m_terrain->mark_texture_map_out_of_date();
    log_terrain->info("{}: {} regions, {} chunks", describe(), m_terrain->get_data().get_region_count(), m_terrain->get_chunks().size());
}

void Terrain_region_operation::undo(App_context& context)
{
    if (m_change == Terrain_region_change::add) {
        remove(context);
    } else {
        insert(context);
    }
    m_terrain->restore_texture_map_freshness(m_replaced_freshness);
}

void Terrain_region_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
}

namespace {

auto format_surface_change(const Terrain_surface_change& change) -> std::string
{
    std::string text;
    if (change.snow_height.has_value()) {
        text += fmt::format("snow height {}", change.snow_height.value());
    }
    if (change.checker_cells.has_value()) {
        text += fmt::format("{}checker cells {}", text.empty() ? "" : ", ", change.checker_cells.value());
    }
    if (change.collision_level.has_value()) {
        text += fmt::format("{}collision level {}", text.empty() ? "" : ", ", change.collision_level.value());
    }
    if (change.height_blend.has_value()) {
        text += fmt::format("{}height blend {}", text.empty() ? "" : ", ", (change.height_blend.value() == Terrain_height_blend::on) ? "on" : "off");
    }
    if (change.blend_width.has_value()) {
        text += fmt::format("{}blend width {}", text.empty() ? "" : ", ", change.blend_width.value());
    }
    if (change.height_influence.has_value()) {
        text += fmt::format("{}height influence {}", text.empty() ? "" : ", ", change.height_influence.value());
    }
    if (change.texture_source.has_value()) {
        text += fmt::format("{}texture source {}", text.empty() ? "" : ", ", erhe::primitive::c_str(change.texture_source.value()));
    }
    if (change.height_map.has_value()) {
        const Terrain_height_map& height_map = change.height_map.value();
        text += fmt::format("{}height map {}", text.empty() ? "" : ", ", height_map.texture ? height_map.texture->get_name() : std::string{"none"});
    }
    if (change.wet_roughness.has_value()) {
        text += fmt::format("{}wet roughness {}", text.empty() ? "" : ", ", change.wet_roughness.value());
    }
    if (change.wet_darkening.has_value()) {
        text += fmt::format("{}wet darkening {}", text.empty() ? "" : ", ", change.wet_darkening.value());
    }
    if (change.macro_variation.has_value()) {
        const Terrain_macro_variation& macro = change.macro_variation.value();
        text += fmt::format(
            "{}macro variation {}, scales {} {} m, strength {}", text.empty() ? "" : ", ",
            (macro.mode == erhe::primitive::Macro_variation_mode::on) ? "on" : "off", macro.scale_0, macro.scale_1, macro.strength
        );
    }
    return text;
}

// The surface with the change's fields applied.
auto apply_surface_change(Terrain_surface surface, const Terrain_surface_change& change) -> Terrain_surface
{
    if (change.snow_height.has_value()) {
        surface.snow_height = change.snow_height.value();
    }
    if (change.checker_cells.has_value()) {
        surface.checker_cells = change.checker_cells.value();
    }
    if (change.collision_level.has_value()) {
        surface.collision_level = change.collision_level.value();
    }
    if (change.height_blend.has_value()) {
        surface.height_blend = change.height_blend.value();
    }
    if (change.blend_width.has_value()) {
        surface.blend_width = change.blend_width.value();
    }
    if (change.height_influence.has_value()) {
        surface.height_influence = change.height_influence.value();
    }
    if (change.texture_source.has_value()) {
        surface.texture_source = change.texture_source.value();
    }
    if (change.height_map.has_value()) {
        surface.height_map = change.height_map.value();
    }
    if (change.wet_roughness.has_value()) {
        surface.wetness.roughness = change.wet_roughness.value();
    }
    if (change.wet_darkening.has_value()) {
        surface.wetness.darkening = change.wet_darkening.value();
    }
    if (change.macro_variation.has_value()) {
        surface.macro_variation = change.macro_variation.value();
    }
    return surface;
}

} // anonymous namespace

Terrain_surface_operation::Terrain_surface_operation(const std::shared_ptr<Terrain>& terrain, const Terrain_surface_change& change)
    : m_terrain{terrain}
    , m_change {change}
{
    ERHE_VERIFY(!change.is_empty());
    set_description(fmt::format("[{}] Terrain surface ({}) of {}", get_serial(), format_surface_change(change), terrain->get_name()));
}

void Terrain_surface_operation::execute(App_context& context)
{
    if (find_terrain_system(*m_terrain) == nullptr) {
        set_refused(fmt::format("terrain '{}' is not in a scene", m_terrain->get_name()));
        return;
    }
    const Terrain_surface current = m_terrain->get_surface();
    m_replaced = Terrain_surface_change{
        .snow_height      = m_change.snow_height     .has_value() ? std::optional<float>{current.snow_height}     : std::optional<float>{},
        .checker_cells    = m_change.checker_cells   .has_value() ? std::optional<int>  {current.checker_cells}   : std::optional<int>{},
        .collision_level  = m_change.collision_level .has_value() ? std::optional<int>  {current.collision_level} : std::optional<int>{},
        .height_blend     = m_change.height_blend    .has_value() ? std::optional<Terrain_height_blend>{current.height_blend} : std::optional<Terrain_height_blend>{},
        .blend_width      = m_change.blend_width     .has_value() ? std::optional<float>{current.blend_width}      : std::optional<float>{},
        .height_influence = m_change.height_influence.has_value() ? std::optional<float>{current.height_influence} : std::optional<float>{},
        .texture_source   = m_change.texture_source  .has_value() ? std::optional<erhe::primitive::Texgen_mode>{current.texture_source} : std::optional<erhe::primitive::Texgen_mode>{},
        .height_map       = m_change.height_map      .has_value() ? std::optional<Terrain_height_map>{current.height_map} : std::optional<Terrain_height_map>{},
        .wet_roughness    = m_change.wet_roughness   .has_value() ? std::optional<float>{current.wetness.roughness} : std::optional<float>{},
        .wet_darkening    = m_change.wet_darkening   .has_value() ? std::optional<float>{current.wetness.darkening} : std::optional<float>{},
        .macro_variation  = m_change.macro_variation .has_value() ? std::optional<Terrain_macro_variation>{current.macro_variation} : std::optional<Terrain_macro_variation>{}
    };
    m_rebuild = m_terrain->set_surface(context, apply_surface_change(current, m_change));
}

void Terrain_surface_operation::undo(App_context& context)
{
    m_rebuild = m_terrain->set_surface(context, apply_surface_change(m_terrain->get_surface(), m_replaced));
}

auto Terrain_surface_operation::get_rebuild() const -> const Terrain_surface_rebuild&
{
    return m_rebuild;
}

void Terrain_surface_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
}

Terrain_resample_operation::Terrain_resample_operation(const std::shared_ptr<Terrain>& terrain, const erhe::terrain::Resample_direction direction)
    : m_terrain  {terrain}
    , m_direction{direction}
{
    set_description(fmt::format("[{}] Terrain {} of {}", get_serial(), erhe::terrain::c_str(direction), terrain->get_name()));
}

void Terrain_resample_operation::swap(App_context& context)
{
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    m_rebuild = m_terrain->swap_data(context, m_data);
    find_terrain_system(*m_terrain)->on_navigation_content_changed(*m_terrain);
    const double elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    log_terrain->info(
        "{}: spacing {} m, region size {}, {} chunks and {} bodies built in {:.1f} ms",
        describe(), m_terrain->get_data().get_sample_spacing(), m_terrain->get_data().get_region_size(), m_rebuild.chunks, m_rebuild.bodies, elapsed_ms
    );
}

void Terrain_resample_operation::execute(App_context& context)
{
    // A queued operation runs later than the click that made it: the terrain may have left its scene or changed.
    if (find_terrain_system(*m_terrain) == nullptr) {
        set_refused(fmt::format("terrain '{}' is not in a scene", m_terrain->get_name()));
        return;
    }
    if (!m_data) {
        const std::optional<std::string> refusal = terrain_resample_refusal(*m_terrain, m_direction);
        if (refusal.has_value()) {
            set_refused(refusal.value());
            return;
        }
        m_data = erhe::terrain::make_resampled_terrain(m_terrain->get_data(), m_direction);
    }
    swap(context);
    const int region_size = m_terrain->get_data().get_region_size();
    m_replaced_checker_cells.reset();
    if (m_terrain->get_checker_cells() > region_size) {
        m_replaced_checker_cells = m_terrain->get_checker_cells();
        m_terrain->set_checker_cells(region_size);
    }
}

void Terrain_resample_operation::undo(App_context& context)
{
    swap(context);
    if (m_replaced_checker_cells.has_value()) {
        m_terrain->set_checker_cells(m_replaced_checker_cells.value());
    }
}

auto Terrain_resample_operation::get_rebuild() const -> const Terrain_surface_rebuild&
{
    return m_rebuild;
}

void Terrain_resample_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
}

Terrain_texture_coordinates_operation::Terrain_texture_coordinates_operation(
    const std::shared_ptr<Terrain>&          terrain,
    erhe::terrain::Texture_displacements&&   displacements,
    const std::shared_ptr<Texture_map_job>&  job
)
    : m_terrain      {terrain}
    , m_displacements{std::move(displacements)}
    , m_job          {job}
{
    for (const auto& [coordinate, values] : m_displacements.regions) {
        m_regions.push_back(coordinate);
    }
    set_description(
        fmt::format(
            "[{}] Terrain {} texture coordinates of {}",
            get_serial(), m_displacements.record.has_value() ? "generate" : "clear", terrain->get_name()
        )
    );
}

void Terrain_texture_coordinates_operation::swap(App_context& context)
{
    m_rebuilt_chunks = m_terrain->swap_texture_displacements(context, m_displacements);
}

void Terrain_texture_coordinates_operation::refuse(const Texture_map_job_outcome outcome, const std::string& reason)
{
    set_refused(reason);
    if (m_job) {
        m_job->finish(outcome, reason, 0);
        m_job.reset();
    }
}

void Terrain_texture_coordinates_operation::execute(App_context& context)
{
    // A queued operation runs later than the request that made it: the terrain may have left its scene or changed.
    if (find_terrain_system(*m_terrain) == nullptr) {
        refuse(Texture_map_job_outcome::refused, fmt::format("terrain '{}' is not in a scene", m_terrain->get_name()));
        return;
    }
    if (!m_executed) {
        if (m_job) {
            const std::optional<std::string> cancel_reason = m_job->get_cancel_reason();
            if (cancel_reason.has_value()) {
                refuse(Texture_map_job_outcome::cancelled, cancel_reason.value());
                return;
            }
            // A stroke open when the result was queued ends before this execute.
            if (m_terrain->get_height_serial() != m_job->get_height_serial()) {
                refuse(
                    Texture_map_job_outcome::discarded,
                    fmt::format("the heights or the regions of terrain '{}' changed while the solve ran", m_terrain->get_name())
                );
                return;
            }
        }
        const std::optional<std::string> refusal = m_displacements.record.has_value()
            ? terrain_texture_coordinates_apply_refusal(*m_terrain, m_regions)
            : terrain_texture_coordinates_clear_refusal(*m_terrain);
        if (refusal.has_value()) {
            refuse(Texture_map_job_outcome::refused, refusal.value());
            return;
        }
        m_executed = true;
    }
    swap(context);
    log_terrain->info("{}: {} chunks rebuilt", describe(), m_rebuilt_chunks);
    if (m_job) {
        m_job->finish(Texture_map_job_outcome::applied, {}, m_rebuilt_chunks);
        m_job.reset();
    }
}

void Terrain_texture_coordinates_operation::undo(App_context& context)
{
    swap(context);
}

auto Terrain_texture_coordinates_operation::get_rebuilt_chunks() const -> std::size_t
{
    return m_rebuilt_chunks;
}

void Terrain_texture_coordinates_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
}

namespace {

auto format_palette_change(const Terrain_palette_change& change) -> std::string
{
    std::string text;
    for (std::size_t entry = 0; entry < change.entries.size(); ++entry) {
        if (!change.entries[entry].has_value()) {
            continue;
        }
        const std::shared_ptr<erhe::primitive::Material>& material = change.entries[entry].value();
        text += fmt::format("{}entry {} {}", text.empty() ? "" : ", ", entry, material ? material->get_name() : std::string{"(none)"});
    }
    if (change.rule.has_value()) {
        text += fmt::format("{}rule", text.empty() ? "" : ", ");
    }
    return text;
}

// The terrain's palette with the change's entries applied.
auto apply_palette_change(Terrain_palette palette, const Terrain_palette_change& change) -> Terrain_palette
{
    for (std::size_t entry = 0; entry < palette.size(); ++entry) {
        if (change.entries[entry].has_value()) {
            palette[entry] = change.entries[entry].value();
        }
    }
    return palette;
}

} // anonymous namespace

Terrain_palette_operation::Terrain_palette_operation(const std::shared_ptr<Terrain>& terrain, const Terrain_palette_change& change)
    : m_terrain{terrain}
    , m_change {change}
{
    ERHE_VERIFY(!change.is_empty());
    set_description(fmt::format("[{}] Terrain palette ({}) of {}", get_serial(), format_palette_change(change), terrain->get_name()));
}

void Terrain_palette_operation::execute(App_context& context)
{
    if (find_terrain_system(*m_terrain) == nullptr) {
        set_refused(fmt::format("terrain '{}' is not in a scene", m_terrain->get_name()));
        return;
    }
    const Terrain_palette& current = m_terrain->get_palette();
    m_replaced = Terrain_palette_change{};
    for (std::size_t entry = 0; entry < current.size(); ++entry) {
        if (m_change.entries[entry].has_value()) {
            m_replaced.entries[entry] = current[entry];
        }
    }
    if (m_change.rule.has_value()) {
        m_replaced.rule = m_terrain->get_surface_rule();
    }
    m_rebuilt_chunks = m_terrain->set_palette(
        context,
        apply_palette_change(current, m_change),
        m_change.rule.has_value() ? m_change.rule.value() : m_terrain->get_surface_rule()
    );
    log_terrain->info("{}: {} chunks rebuilt", describe(), m_rebuilt_chunks);
}

void Terrain_palette_operation::undo(App_context& context)
{
    m_rebuilt_chunks = m_terrain->set_palette(
        context,
        apply_palette_change(m_terrain->get_palette(), m_replaced),
        m_replaced.rule.has_value() ? m_replaced.rule.value() : m_terrain->get_surface_rule()
    );
}

auto Terrain_palette_operation::get_rebuilt_chunks() const -> std::size_t
{
    return m_rebuilt_chunks;
}

void Terrain_palette_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_terrain.get());
    for (const Terrain_palette_change* change : {&m_change, &m_replaced}) {
        for (const std::optional<std::shared_ptr<erhe::primitive::Material>>& entry : change->entries) {
            if (entry.has_value() && entry.value()) {
                out_items.insert(entry.value().get());
            }
        }
    }
}

} // namespace editor
