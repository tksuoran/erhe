#include "terrain/terrain.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_system.hpp"
#include "terrain/terrain_texture_map_job.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"

#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_terrain/terrain_chunk.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <random>
#include <string>
#include <utility>

namespace editor {

namespace {

enum class Layout_axis : unsigned int
{
    columns = 0,
    rows
};

// The allocated coordinates of one axis and their neighbours, sorted; a skipped run becomes one gap entry.
void fill_layout_axis(const erhe::terrain::Region_map& regions, const Layout_axis layout_axis, std::vector<int>& axis)
{
    axis.clear();
    for (const auto& [coordinate, region] : regions) {
        const int value = (layout_axis == Layout_axis::columns) ? coordinate.x : coordinate.y;
        axis.push_back(value - 1);
        axis.push_back(value);
        axis.push_back(value + 1);
    }
    std::sort(axis.begin(), axis.end());
    axis.erase(std::unique(axis.begin(), axis.end()), axis.end());
    // One gap entry between each two runs, written from the back in one pass.
    std::size_t gap_count = 0;
    for (std::size_t i = 1; i < axis.size(); ++i) {
        if (axis[i] != (axis[i - 1] + 1)) {
            ++gap_count;
        }
    }
    const std::size_t value_count = axis.size();
    axis.resize(value_count + gap_count);
    std::size_t write = axis.size();
    for (std::size_t read = value_count; read > 0; --read) {
        const int value = axis[read - 1];
        axis[--write] = value;
        if ((read > 1) && (value != (axis[read - 2] + 1))) {
            axis[--write] = Terrain_region_layout::gap_coordinate;
        }
    }
}

} // anonymous namespace

Terrain::Terrain(const std::string_view name, const float sample_spacing, const int region_size)
    : Item{name}
    , m_data{std::make_unique<erhe::terrain::Terrain_data>(sample_spacing, region_size)}
{
}

Terrain::~Terrain() noexcept = default;

auto Terrain::get_data() -> erhe::terrain::Terrain_data&
{
    return *m_data;
}

auto Terrain::get_data() const -> const erhe::terrain::Terrain_data&
{
    return *m_data;
}

auto Terrain::get_snow_height() const -> float
{
    return m_snow_height;
}

auto Terrain::get_material() const -> const std::shared_ptr<erhe::primitive::Material>&
{
    return m_material;
}

auto Terrain::get_chunks() const -> const Terrain_chunk_map&
{
    return m_chunks;
}

auto Terrain::find_chunk(const erhe::scene::Mesh& mesh) const -> const Terrain_chunk*
{
    // A chunk mesh stands at the local position of its first sample, a whole number of chunk lengths.
    const glm::vec3  origin       = mesh.parent_from_node_transform().get_translation();
    const float      chunk_length = m_data->get_sample_spacing() * static_cast<float>(erhe::terrain::chunk_quad_count);
    const glm::ivec2 coordinate{
        static_cast<int>(std::lround(origin.x / chunk_length)),
        static_cast<int>(std::lround(origin.z / chunk_length))
    };
    const Terrain_chunk_map::const_iterator i = m_chunks.find(coordinate);
    return ((i != m_chunks.end()) && (i->second.mesh.get() == &mesh)) ? &i->second : nullptr;
}

auto Terrain::get_chunk_root() const -> const std::shared_ptr<erhe::scene::Node>&
{
    return m_chunk_root;
}

auto Terrain::set_snow_height(App_context& context, const float snow_height) -> std::size_t
{
    ERHE_VERIFY(!snow_height_refusal(snow_height).has_value());
    m_snow_height       = snow_height;
    m_built_snow_height = snow_height;
    return update_all_chunks(context);
}

auto Terrain::get_checker_cells() const -> int
{
    return m_checker_cells;
}

void Terrain::set_checker_cells(const int checker_cells)
{
    ERHE_VERIFY(!checker_cells_refusal(checker_cells, m_data->get_region_size()).has_value());
    m_checker_cells = checker_cells;
    // The terrain's own write to its sealed part; the checker draws one cell per transformed texcoord unit.
    const float scale = static_cast<float>(checker_cells);
    m_material->set_lock_edit(false);
    m_material->set_slot_uv_transform(m_material->get_data().texture_samplers.base_color, 0.0f, glm::vec2{0.0f, 0.0f}, glm::vec2{scale, scale});
    m_material->set_lock_edit(true);
}

auto Terrain::get_surface() const -> Terrain_surface
{
    return Terrain_surface{
        .snow_height      = m_snow_height,
        .checker_cells    = m_checker_cells,
        .collision_level  = m_collision_level,
        .height_blend     = m_height_blend,
        .blend_width      = m_blend_width,
        .height_influence = m_height_influence,
        .texture_source   = m_texture_source,
        .height_map       = m_height_map,
        .wetness          = m_wetness,
        .macro_variation  = m_macro_variation
    };
}

auto Terrain::get_macro_variation() const -> const Terrain_macro_variation&
{
    return m_macro_variation;
}

void Terrain::set_macro_variation(const Terrain_macro_variation& macro_variation)
{
    m_macro_variation = macro_variation;
    ERHE_VERIFY(!macro_variation_refusal(macro_variation).has_value());
    m_material->set_lock_edit(false);
    m_material->set_macro_variation(
        erhe::primitive::Macro_variation{
            .mode     = macro_variation.mode,
            .color_0  = macro_variation.color_0,
            .color_1  = macro_variation.color_1,
            .scale_0  = macro_variation.scale_0,
            .scale_1  = macro_variation.scale_1,
            .strength = macro_variation.strength
        }
    );
    m_material->set_lock_edit(true);
}

auto Terrain::get_wetness() const -> const Terrain_wetness&
{
    return m_wetness;
}

void Terrain::set_wetness(const Terrain_wetness& wetness)
{
    m_wetness = wetness;
    ERHE_VERIFY(!wetness_refusal(wetness).has_value());
    // The terrain's own write to its sealed part; the chunk vertex color alpha is the wetness under a palette.
    m_material->set_lock_edit(false);
    m_material->set_layer_wetness(
        erhe::primitive::Layer_wetness{
            .source    = erhe::primitive::Layer_wetness_source::vertex_alpha,
            .roughness = wetness.roughness,
            .darkening = wetness.darkening
        }
    );
    m_material->set_lock_edit(true);
}

auto Terrain::get_height_map() const -> const Terrain_height_map&
{
    return m_height_map;
}

void Terrain::set_height_map(const Terrain_height_map& height_map)
{
    m_height_map = height_map;
    ERHE_VERIFY(!height_map_refusal(height_map).has_value());
    // The terrain's own write to its sealed part. Its detail blend switch stays off: the slot is the layers' height.
    const erhe::primitive::Material_texture_sampler& slot = m_material->get_data().texture_samplers.detail_blend;
    m_material->set_lock_edit(false);
    m_material->set_slot_texture(slot, height_map.texture);
    m_material->set_detail_blend_height_channel(height_map.channel);
    m_material->set_slot_uv_transform(slot, height_map.rotation, height_map.offset, height_map.scale);
    m_material->set_lock_edit(true);
}

auto Terrain::get_texture_source() const -> erhe::primitive::Texgen_mode
{
    return m_texture_source;
}

void Terrain::set_texture_source(const erhe::primitive::Texgen_mode texture_source)
{
    m_texture_source = texture_source;
    // The terrain's own write to its sealed part; the layer mix samples at the base color slot's texgen mode.
    m_material->set_lock_edit(false);
    m_material->set_slot_texgen_mode(m_material->get_data().texture_samplers.base_color, texture_source);
    m_material->set_lock_edit(true);
}

void Terrain::write_terrain_uv_scale()
{
    m_material->set_lock_edit(false);
    m_material->set_terrain_uv_scale(static_cast<float>(m_data->get_region_size()) * m_data->get_sample_spacing());
    m_material->set_lock_edit(true);
}

auto Terrain::get_height_blend() const -> Terrain_height_blend
{
    return m_height_blend;
}

auto Terrain::get_blend_width() const -> float
{
    return m_blend_width;
}

auto Terrain::get_height_influence() const -> float
{
    return m_height_influence;
}

void Terrain::set_height_blend(const Terrain_height_blend height_blend, const float blend_width, const float height_influence)
{
    ERHE_VERIFY(!blend_width_refusal(blend_width).has_value());
    ERHE_VERIFY(!height_influence_refusal(height_influence).has_value());
    m_height_blend     = height_blend;
    m_blend_width      = blend_width;
    m_height_influence = height_influence;
    // The terrain's own write to its sealed part; the layered material's detail blend values are the blend's.
    m_material->set_lock_edit(false);
    m_material->set_layer_height_blend(height_blend == Terrain_height_blend::on);
    m_material->set_detail_blend_transition_width(blend_width);
    m_material->set_detail_blend_height_influence(height_influence);
    m_material->set_lock_edit(true);
}

auto Terrain::set_surface(App_context& context, const Terrain_surface& surface) -> Terrain_surface_rebuild
{
    Terrain_surface_rebuild rebuild{};
    set_checker_cells(surface.checker_cells);
    set_height_blend(surface.height_blend, surface.blend_width, surface.height_influence);
    set_texture_source(surface.texture_source);
    set_height_map(surface.height_map);
    set_wetness(surface.wetness);
    set_macro_variation(surface.macro_variation);
    if (surface.collision_level != m_collision_level) {
        rebuild.bodies = set_collision_level(context, surface.collision_level);
    }
    if (surface.snow_height != m_snow_height) {
        rebuild.chunks = set_snow_height(context, surface.snow_height);
    }
    return rebuild;
}

void Terrain::write_surface(const Terrain_surface& surface)
{
    m_snow_height      = surface.snow_height;
    m_checker_cells    = surface.checker_cells;
    m_collision_level  = surface.collision_level;
    m_height_blend     = surface.height_blend;
    m_blend_width      = surface.blend_width;
    m_height_influence = surface.height_influence;
    m_texture_source   = surface.texture_source;
    m_height_map       = surface.height_map;
    m_wetness          = surface.wetness;
    m_macro_variation  = surface.macro_variation;
    if (m_surface_written) {
        return;
    }
    m_surface_written = true;
    Terrain_system* const system = find_terrain_system(*this);
    if (system != nullptr) { // else register_terrain() queues it
        system->queue_written_surface(*this);
    }
}

void Terrain::apply_written_surface(App_context& context)
{
    if (!m_surface_written) {
        return;
    }
    m_surface_written = false;
    const bool snow_height_changed     = (m_snow_height     != m_built_snow_height);
    const bool collision_level_changed = (m_collision_level != m_built_collision_level);
    static_cast<void>(set_surface(context, get_surface())); // the material; the settings are the stored ones
    if (collision_level_changed) {
        static_cast<void>(set_collision_level(context, m_collision_level));
    }
    if (snow_height_changed) {
        static_cast<void>(set_snow_height(context, m_snow_height));
    }
}

auto Terrain::get_palette() const -> const Terrain_palette&
{
    return m_palette;
}

auto Terrain::get_surface_rule() const -> const erhe::terrain::Surface_rule&
{
    return m_surface_rule;
}

auto Terrain::set_palette(App_context& context, const Terrain_palette& palette, const erhe::terrain::Surface_rule& rule) -> std::size_t
{
    ERHE_VERIFY(!surface_rule_refusal(rule).has_value());
    const bool had_palette  = has_palette_entry(m_palette);
    const bool has_palette  = has_palette_entry(palette);
    const bool rule_changed =
        (rule.flat_entry != m_surface_rule.flat_entry) || (rule.steep_entry != m_surface_rule.steep_entry) || (rule.snow_entry != m_surface_rule.snow_entry);
    const erhe::terrain::Surface_entry_mask set_entries_before = get_set_entries();
    m_palette      = palette;
    m_surface_rule = rule;
    // The terrain's own write to its sealed part.
    m_material->set_lock_edit(false);
    m_material->set_layer_materials(m_palette);
    m_material->set_lock_edit(true);
    // The weights are vertex data, and a palette turning empty or non-empty changes the vertex format. A painted share
    // of an entry without a material takes the rule's weights.
    const bool set_entries_changed = (get_set_entries() != set_entries_before) && (get_painted_sample_count() > 0);
    const bool rebuild = (had_palette != has_palette) || (has_palette && (rule_changed || set_entries_changed));
    if (!rebuild || m_chunks.empty()) {
        return 0;
    }
    return update_all_chunks(context);
}

auto Terrain::get_set_entries() const -> erhe::terrain::Surface_entry_mask
{
    erhe::terrain::Surface_entry_mask mask = 0;
    for (std::size_t entry = 0; entry < m_palette.size(); ++entry) {
        if (m_palette[entry]) {
            mask = static_cast<erhe::terrain::Surface_entry_mask>(mask | (1u << entry));
        }
    }
    return mask;
}

auto Terrain::get_painted_sample_count() const -> std::size_t
{
    std::size_t count = 0;
    for (const auto& [coordinate, region] : m_data->get_regions()) {
        for (const erhe::terrain::Surface_sample sample : region->get_surface()) {
            if (sample.is_painted()) {
                ++count;
            }
        }
    }
    return count;
}

auto Terrain::get_walkability_sample_count(const erhe::terrain::Walkability value) const -> std::size_t
{
    std::size_t count = 0;
    for (const auto& [coordinate, region] : m_data->get_regions()) {
        const std::span<const erhe::terrain::Walkability> samples = std::as_const(*region).get_walkability();
        count += static_cast<std::size_t>(std::count(samples.begin(), samples.end(), value));
    }
    return count;
}

auto Terrain::get_color_painted_sample_count() const -> std::size_t
{
    std::size_t count = 0;
    for (const auto& [coordinate, region] : m_data->get_regions()) {
        const std::span<const erhe::terrain::Color_sample> samples = std::as_const(*region).get_color();
        count += static_cast<std::size_t>(std::count_if(samples.begin(), samples.end(), [](const erhe::terrain::Color_sample sample) { return !sample.is_neutral(); }));
    }
    return count;
}

auto Terrain::get_collision_level() const -> int
{
    return m_collision_level;
}

auto Terrain::set_collision_level(App_context& context, const int collision_level) -> std::size_t
{
    ERHE_VERIFY(!collision_level_refusal(collision_level).has_value());
    m_collision_level       = collision_level;
    m_built_collision_level = collision_level;
    Terrain_system* const system = find_terrain_system(*this);
    if (system == nullptr) {
        return 0;
    }
    system->set_collision_indices(*this);
    return update_collision(context);
}

auto Terrain::update_collision(App_context& context) -> std::size_t
{
    Terrain_system* const system = find_terrain_system(*this);
    ERHE_VERIFY(system != nullptr);
    return system->update_collision(context, *this);
}

void Terrain::discard_collision_changes()
{
    for (auto& [coordinate, chunk] : m_chunks) {
        chunk.collision_dirty = false;
        chunk.body_surface    = chunk.surface; // the same heights, and the previous soup is released
        chunk.collision_changed = erhe::terrain::Sample_rectangle{};
    }
}

auto Terrain::get_collision_body_count() const -> std::size_t
{
    std::size_t count = 0;
    for (const auto& [coordinate, chunk] : m_chunks) {
        if (get_node_rigid_body(*chunk.mesh) != nullptr) {
            ++count;
        }
    }
    return count;
}

auto Terrain::get_collision_dirty_count() const -> std::size_t
{
    std::size_t count = 0;
    for (const auto& [coordinate, chunk] : m_chunks) {
        if (chunk.collision_dirty) {
            ++count;
        }
    }
    return count;
}

auto Terrain::get_height_range() const -> std::optional<glm::vec2>
{
    return m_height_range;
}

auto Terrain::get_storage_id() const -> std::uint64_t
{
    return m_storage_id;
}

void Terrain::set_storage_id(const std::uint64_t storage_id)
{
    m_storage_id = storage_id;
}

auto Terrain::get_dirty_regions() const -> const Terrain_dirty_regions&
{
    return m_dirty_regions;
}

auto Terrain::get_dirty_surface_regions() const -> const Terrain_dirty_regions&
{
    return m_dirty_surface_regions;
}

auto Terrain::get_dirty_texcoord_regions() const -> const Terrain_dirty_regions&
{
    return m_dirty_texcoord_regions;
}

auto Terrain::get_dirty_walkability_regions() const -> const Terrain_dirty_regions&
{
    return m_dirty_walkability_regions;
}

auto Terrain::get_dirty_color_regions() const -> const Terrain_dirty_regions&
{
    return m_dirty_color_regions;
}

auto Terrain::get_stored_container() const -> const std::filesystem::path&
{
    return m_stored_container;
}

void Terrain::set_stored(
    const std::filesystem::path& container,
    const Terrain_dirty_regions& stored_heights,
    const Terrain_dirty_regions& stored_surfaces,
    const Terrain_dirty_regions& stored_texcoords,
    const Terrain_dirty_regions& stored_walkability,
    const Terrain_dirty_regions& stored_color
)
{
    m_stored_container = container;
    const auto clean = [](Terrain_dirty_regions& dirty, const Terrain_dirty_regions& stored) {
        for (const auto& [region, serial] : stored) {
            const Terrain_dirty_regions::iterator i = dirty.find(region);
            if ((i != dirty.end()) && (i->second == serial)) {
                dirty.erase(i);
            }
        }
    };
    clean(m_dirty_regions,         stored_heights);
    clean(m_dirty_surface_regions, stored_surfaces);
    clean(m_dirty_texcoord_regions, stored_texcoords);
    clean(m_dirty_walkability_regions, stored_walkability);
    clean(m_dirty_color_regions,       stored_color);
}

void Terrain::forget_stored()
{
    m_stored_container.clear();
}

auto Terrain::get_unread_regions() const -> const std::vector<glm::ivec2>&
{
    return m_unread_regions;
}

void Terrain::set_unread_regions(std::vector<glm::ivec2> unread_regions)
{
    m_unread_regions = std::move(unread_regions);
}

void Terrain::mark_region_dirty(const glm::ivec2 region)
{
    m_dirty_regions[region] = ++m_change_serial;
}

void Terrain::mark_surface_dirty(const glm::ivec2 region)
{
    m_dirty_surface_regions[region] = ++m_change_serial;
}

void Terrain::mark_texcoord_dirty(const glm::ivec2 region)
{
    m_dirty_texcoord_regions[region] = ++m_change_serial;
}

void Terrain::mark_walkability_dirty(const glm::ivec2 region)
{
    m_dirty_walkability_regions[region] = ++m_change_serial;
}

void Terrain::mark_color_dirty(const glm::ivec2 region)
{
    m_dirty_color_regions[region] = ++m_change_serial;
}

auto Terrain::swap_texture_displacements(App_context& context, erhe::terrain::Texture_displacements& displacements) -> std::size_t
{
    m_data->swap_texture_displacements(displacements);
    // A save writes or removes every region's item.
    for (const auto& [coordinate, region] : m_data->get_regions()) {
        mark_texcoord_dirty(coordinate);
    }
    return update_all_chunks(context);
}

auto Terrain::mark_texture_map_out_of_date() -> std::optional<erhe::terrain::Texture_map_freshness>
{
    const std::optional<erhe::terrain::Texture_map_record>& record = m_data->get_texture_map_record();
    if (!record.has_value()) {
        return {};
    }
    const erhe::terrain::Texture_map_freshness replaced = record->freshness;
    m_data->set_texture_map_freshness(erhe::terrain::Texture_map_freshness::out_of_date);
    return replaced;
}

auto Terrain::get_height_serial() const -> std::uint64_t
{
    return m_height_serial;
}

auto Terrain::get_texture_map_job() const -> const std::shared_ptr<Texture_map_job>&
{
    return m_texture_map_job;
}

void Terrain::set_texture_map_job(const std::shared_ptr<Texture_map_job>& job)
{
    m_texture_map_job = job;
}

void Terrain::restore_texture_map_freshness(const std::optional<erhe::terrain::Texture_map_freshness> freshness)
{
    // The undo order of the stack puts back the data the change was made on: coordinates exactly when it saw them.
    ERHE_VERIFY(freshness.has_value() == m_data->has_texture_displacements());
    if (freshness.has_value()) {
        m_data->set_texture_map_freshness(freshness.value());
    }
}

auto Terrain::update_chunks(App_context& context, const std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t
{
    ++m_height_serial;
    for (const erhe::terrain::Sample_rectangle& rectangle : changed_samples) {
        m_data->get_overlapping_regions(rectangle, m_overlap_scratch);
        for (const glm::ivec2 region : m_overlap_scratch) {
            mark_region_dirty(region);
        }
    }
    return rebuild_chunks(context, changed_samples, Terrain_chunk_change::heights);
}

auto Terrain::update_surface_chunks(App_context& context, const std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t
{
    for (const erhe::terrain::Sample_rectangle& rectangle : changed_samples) {
        m_data->get_overlapping_regions(rectangle, m_overlap_scratch);
        for (const glm::ivec2 region : m_overlap_scratch) {
            mark_surface_dirty(region);
        }
    }
    return rebuild_chunks(context, changed_samples, Terrain_chunk_change::surface);
}

auto Terrain::update_walkability(App_context& context, const std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t
{
    for (const erhe::terrain::Sample_rectangle& rectangle : changed_samples) {
        m_data->get_overlapping_regions(rectangle, m_overlap_scratch);
        for (const glm::ivec2 region : m_overlap_scratch) {
            mark_walkability_dirty(region);
        }
    }
    // Only the overlay's class reads the layer, and the chunks carry it only while a view shows the overlay.
    const Terrain_system* const system = find_terrain_system(*this);
    ERHE_VERIFY(system != nullptr);
    if (!system->is_walkability_class_built()) {
        return 0;
    }
    return rebuild_chunks(context, changed_samples, Terrain_chunk_change::walkability);
}

auto Terrain::update_color_chunks(App_context& context, const std::span<const erhe::terrain::Sample_rectangle> changed_samples) -> std::size_t
{
    for (const erhe::terrain::Sample_rectangle& rectangle : changed_samples) {
        m_data->get_overlapping_regions(rectangle, m_overlap_scratch);
        for (const glm::ivec2 region : m_overlap_scratch) {
            mark_color_dirty(region);
        }
    }
    return rebuild_chunks(context, changed_samples, Terrain_chunk_change::color);
}

auto Terrain::update_layer_chunks(
    App_context&                                           context,
    const Terrain_layer                                    layer,
    const std::span<const erhe::terrain::Sample_rectangle> changed_samples
) -> std::size_t
{
    switch (layer) {
        case Terrain_layer::heights:     return update_chunks(context, changed_samples);
        case Terrain_layer::surface:     return update_surface_chunks(context, changed_samples);
        case Terrain_layer::walkability: return update_walkability(context, changed_samples);
        case Terrain_layer::color:       return update_color_chunks(context, changed_samples);
    }
    ERHE_FATAL("unknown terrain layer");
}

auto Terrain::rebuild_chunks(
    App_context&                                           context,
    const std::span<const erhe::terrain::Sample_rectangle> changed_samples,
    const Terrain_chunk_change                             change
) -> std::size_t
{
    Terrain_system* const system = find_terrain_system(*this);
    ERHE_VERIFY(system != nullptr);
    const std::size_t built_count = system->update_chunks(context, *this, changed_samples, change);
    // Every allocated sample is on a drawn quad, so the chunks' surface extremes are the terrain's (one pass over the chunks).
    m_height_range.reset();
    for (const auto& [coordinate, chunk] : m_chunks) {
        if (!m_height_range.has_value()) {
            m_height_range = chunk.height_range;
        } else {
            m_height_range = glm::vec2{std::min(m_height_range->x, chunk.height_range.x), std::max(m_height_range->y, chunk.height_range.y)};
        }
    }
    return built_count;
}

void Terrain::add_region(const glm::ivec2 region, const erhe::terrain::Region_fill& fill)
{
    static_cast<void>(m_data->add_region(region));
    ++m_height_serial;
    erhe::terrain::fill_region(*m_data, region, fill);
    // Unpainted: a save removes a surface, walkability or color item the container may still hold for that coordinate.
    mark_region_dirty(region);
    mark_surface_dirty(region);
    mark_texcoord_dirty(region);
    mark_walkability_dirty(region);
    mark_color_dirty(region);
    update_region_layout();
}

void Terrain::insert_region(const glm::ivec2 region, std::unique_ptr<erhe::terrain::Region> heights)
{
    static_cast<void>(m_data->insert_region(region, std::move(heights)));
    ++m_height_serial;
    mark_region_dirty(region);
    mark_surface_dirty(region);
    mark_texcoord_dirty(region);
    mark_walkability_dirty(region);
    mark_color_dirty(region);
    update_region_layout();
}

auto Terrain::remove_region(const glm::ivec2 region) -> std::unique_ptr<erhe::terrain::Region>
{
    std::unique_ptr<erhe::terrain::Region> heights = m_data->remove_region(region);
    ++m_height_serial;
    // A save deletes the items of a region the terrain does not hold.
    m_dirty_regions.erase(region);
    m_dirty_surface_regions.erase(region);
    m_dirty_texcoord_regions.erase(region);
    m_dirty_walkability_regions.erase(region);
    m_dirty_color_regions.erase(region);
    update_region_layout();
    return heights;
}

auto Terrain::swap_data(App_context& context, std::unique_ptr<erhe::terrain::Terrain_data>& data) -> Terrain_surface_rebuild
{
    ERHE_VERIFY(data);
    Terrain_system* const system = find_terrain_system(*this);
    ERHE_VERIFY(system != nullptr);
    const float previous_spacing = m_data->get_sample_spacing();
    // The chunk grid follows the sample spacing, so no chunk is kept; the detached ones hold the surface bodies rested on.
    const Terrain_chunk_map previous_chunks = system->detach_chunks(context, *this);
    std::swap(m_data, data);
    ++m_height_serial;
    // The container holds the regions at the other resolution.
    for (const auto& [coordinate, region] : m_data->get_regions()) {
        mark_region_dirty(coordinate);
        mark_surface_dirty(coordinate);
        mark_texcoord_dirty(coordinate);
        mark_walkability_dirty(coordinate);
        mark_color_dirty(coordinate);
    }
    update_region_layout();
    write_terrain_uv_scale();
    Terrain_surface_rebuild rebuild{};
    rebuild.chunks = update_all_chunks(context);
    rebuild.bodies = system->update_swapped_collision(context, *this, previous_chunks, previous_spacing);
    return rebuild;
}

auto Terrain::get_region_layout() const -> const Terrain_region_layout&
{
    return m_region_layout;
}

void Terrain::update_region_layout()
{
    fill_layout_axis(m_data->get_regions(), Layout_axis::columns, m_region_layout.columns);
    fill_layout_axis(m_data->get_regions(), Layout_axis::rows,    m_region_layout.rows);
}

auto Terrain::update_all_chunks(App_context& context) -> std::size_t
{
    const erhe::terrain::Sample_rectangle bounds = m_data->get_allocated_bounds();
    if (bounds.is_empty()) {
        return 0;
    }
    // New chunks are collision dirty as made; the chunks a look change rebuilds keep their bodies.
    return rebuild_chunks(context, std::span<const erhe::terrain::Sample_rectangle>{&bounds, 1}, Terrain_chunk_change::look);
}

auto Terrain::get_local_position(const glm::vec3 world_position) const -> glm::vec2
{
    const glm::vec3 local = transform_point_from_world_to_local(world_position);
    return glm::vec2{local.x, local.z};
}

auto Terrain::get_world_height(const glm::vec3 world_position) const -> std::optional<float>
{
    const glm::vec2            local  = get_local_position(world_position);
    const std::optional<float> height = m_data->get_height(local);
    if (!height.has_value()) {
        return {};
    }
    return transform_point_from_local_to_world(glm::vec3{local.x, height.value(), local.y}).y;
}

auto Terrain::get_world_normal(const glm::vec3 world_position) const -> std::optional<glm::vec3>
{
    const std::optional<glm::vec3> normal = m_data->get_normal(get_local_position(world_position));
    if (!normal.has_value()) {
        return {};
    }
    return glm::normalize(transform_direction_from_local_to_world(normal.value()));
}

auto Terrain::intersect_world_ray(const glm::vec3 world_origin, const glm::vec3 world_direction, const float max_distance) const -> std::optional<erhe::terrain::Ray_hit>
{
    const std::optional<erhe::terrain::Ray_hit> local_hit = erhe::terrain::intersect_ray(
        *m_data,
        transform_point_from_world_to_local(world_origin),
        transform_direction_from_world_to_local(world_direction),
        max_distance
    );
    if (!local_hit.has_value()) {
        return {};
    }
    erhe::terrain::Ray_hit hit = local_hit.value();
    hit.position = transform_point_from_local_to_world(hit.position);
    hit.normal   = glm::normalize(transform_direction_from_local_to_world(hit.normal));
    return hit;
}

auto make_terrain(const std::string_view name, const float sample_spacing, const int region_size) -> std::shared_ptr<Terrain>
{
    std::shared_ptr<Terrain> terrain = std::make_shared<Terrain>(name, sample_spacing, region_size);
    thread_local std::mt19937_64 random_engine{std::random_device{}()};
    terrain->m_storage_id = random_engine();
    // World axes and unit scale (D6, Q4): only the translation is edited.
    terrain->enable_flag_bits(
        erhe::Item_flags::content          |
        erhe::Item_flags::show_in_ui       |
        erhe::Item_flags::session_only     |
        erhe::Item_flags::lock_rotation_mask |
        erhe::Item_flags::lock_scale_mask
    );
    std::shared_ptr<erhe::primitive::Material> material = std::make_shared<erhe::primitive::Material>(
        erhe::primitive::Material_create_info{
            .name   = "Terrain material",
            .values = {
                .base_color = glm::vec3{1.0f, 1.0f, 1.0f},
                .roughness  = glm::vec2{0.9f, 0.9f},
                .metallic   = 0.0f
            }
        }
    );
    material->enable_flag_bits(erhe::Item_flags::session_only);
    material->disable_flag_bits(erhe::Item_flags::show_in_ui);
    // The material sits under the terrain, its home without a content library entry.
    material->set_parent(terrain);
    seal_terrain_part(*material);
    terrain->m_material = material;
    terrain->set_checker_cells(default_checker_cells);
    terrain->set_height_blend(default_height_blend, default_blend_width, default_height_influence);
    terrain->set_texture_source(default_texture_source);
    terrain->set_height_map(Terrain_height_map{});
    terrain->set_wetness(Terrain_wetness{});
    terrain->set_macro_variation(Terrain_macro_variation{});
    terrain->write_terrain_uv_scale();
    // Node to mesh resolution (erhe::scene::get_mesh()) looks at direct children: the terrain has no mesh child.
    std::shared_ptr<erhe::scene::Node> chunk_root = std::make_shared<erhe::scene::Xform>("chunks");
    chunk_root->enable_flag_bits(erhe::Item_flags::session_only);
    chunk_root->disable_flag_bits(erhe::Item_flags::show_in_ui);
    chunk_root->set_parent(terrain);
    seal_terrain_part(*chunk_root);
    terrain->m_chunk_root = chunk_root;
    return terrain;
}

void seal_terrain_part(erhe::Item_base& part)
{
    part.enable_flag_bits(erhe::Item_flags::lock_channel_mask);
    part.set_lock_edit(true); // last: it seals the part's values
}

auto find_part_terrain(const erhe::Item_base& item) -> Terrain*
{
    const erhe::Hierarchy* const hierarchy = dynamic_cast<const erhe::Hierarchy*>(&item);
    if (hierarchy == nullptr) {
        return nullptr;
    }
    for (std::shared_ptr<erhe::Hierarchy> ancestor = hierarchy->get_parent().lock(); ancestor; ancestor = ancestor->get_parent().lock()) {
        Terrain* const terrain = dynamic_cast<Terrain*>(ancestor.get());
        if (terrain != nullptr) {
            return terrain;
        }
    }
    return nullptr;
}

auto find_chunk_terrain(const erhe::scene::Mesh& mesh) -> Terrain*
{
    // Two parent reads: the chunk root, then the terrain.
    const std::shared_ptr<erhe::scene::Node> chunk_root = mesh.get_parent_node();
    if (!chunk_root) {
        return nullptr;
    }
    const std::shared_ptr<erhe::scene::Node> owner   = chunk_root->get_parent_node();
    Terrain* const                           terrain = dynamic_cast<Terrain*>(owner.get());
    return ((terrain != nullptr) && (terrain->get_chunk_root() == chunk_root)) ? terrain : nullptr;
}

auto terrain_part_refusal(const erhe::Item_base& item) -> std::optional<std::string>
{
    const Terrain* const terrain = find_part_terrain(item);
    if (terrain == nullptr) {
        return {};
    }
    return fmt::format("'{}' is part of the terrain '{}'; edit, move or delete the terrain itself", item.get_name(), terrain->get_name());
}

auto refuses_terrain_child(const erhe::Hierarchy& parent) -> bool
{
    return (dynamic_cast<const Terrain*>(&parent) != nullptr) || (find_part_terrain(parent) != nullptr);
}

auto terrain_child_refusal(const erhe::Hierarchy& parent) -> std::optional<std::string>
{
    if (!refuses_terrain_child(parent)) {
        return {};
    }
    return fmt::format("'{}' is a terrain or part of one; nothing is added under it", parent.get_name());
}

auto find_terrain_system(const Terrain& terrain) -> Terrain_system*
{
    Scene_root* const scene_root = dynamic_cast<Scene_root*>(terrain.get_item_host());
    return (scene_root != nullptr) ? &scene_root->get_terrain_system() : nullptr;
}

} // namespace editor
