#pragma once

#include "operations/operation.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_texture_map_job.hpp"

#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_resample.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <unordered_set>
#include <vector>

namespace editor {

class App_context;
class Terrain;

enum class Terrain_region_change : unsigned int
{
    add = 0,
    remove
};

// Adds or removes one region of a terrain (doc/plans/terrain_design.md D8, doc/editor/terrain.md "Operations").
class Terrain_region_operation : public Operation
{
public:
    // The fill is used by an add; the caller checked terrain_region_add_refusal() / terrain_region_remove_refusal().
    Terrain_region_operation(
        const std::shared_ptr<Terrain>&   terrain,
        glm::ivec2                        region,
        Terrain_region_change             change,
        const erhe::terrain::Region_fill& fill
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    void insert(App_context& context);
    void remove(App_context& context);
    void notify_regions_changed(App_context& context);

    std::shared_ptr<Terrain>                m_terrain;
    glm::ivec2                              m_region;
    Terrain_region_change                   m_change;
    erhe::terrain::Region_fill              m_fill;
    // The region's heights while it is out of the terrain; empty before an add's first execute.
    std::unique_ptr<erhe::terrain::Region>  m_heights;
    bool                                    m_executed{false};
    // The texture map freshness execute replaced.
    std::optional<erhe::terrain::Texture_map_freshness> m_replaced_freshness;
};

// Sets the changed fields of a terrain's surface look (doc/editor/terrain.md "Operations").
class Terrain_surface_operation : public Operation
{
public:
    // The change holds at least one field; the caller checked each field's refusal function.
    Terrain_surface_operation(const std::shared_ptr<Terrain>& terrain, const Terrain_surface_change& change);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

    // The chunks and bodies the last execute or undo rebuilt.
    [[nodiscard]] auto get_rebuild() const -> const Terrain_surface_rebuild&;

private:
    std::shared_ptr<Terrain> m_terrain;
    Terrain_surface_change   m_change;
    // The changed fields' values execute replaced.
    Terrain_surface_change   m_replaced;
    Terrain_surface_rebuild  m_rebuild{};
};

// Upsamples or downsamples a terrain (doc/editor/terrain.md "Operations"): the first execute makes the resampled data,
// and each side swaps the kept data in.
class Terrain_resample_operation : public Operation
{
public:
    Terrain_resample_operation(const std::shared_ptr<Terrain>& terrain, erhe::terrain::Resample_direction direction);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

    // The chunks and bodies the last execute or undo built.
    [[nodiscard]] auto get_rebuild() const -> const Terrain_surface_rebuild&;

private:
    void swap(App_context& context);

    std::shared_ptr<Terrain>                     m_terrain;
    erhe::terrain::Resample_direction            m_direction;
    // The data the terrain does not hold: the resampled data before execute, the replaced data after it.
    std::unique_ptr<erhe::terrain::Terrain_data> m_data;
    // The checker cells execute clamped to the new region size.
    std::optional<int>                           m_replaced_checker_cells;
    Terrain_surface_rebuild                      m_rebuild{};
};

// Generates or clears a terrain's texture coordinates as one undo step (doc/editor/terrain.md "Operations"): each
// side swaps the kept displacements in and rebuilds every chunk.
class Terrain_texture_coordinates_operation : public Operation
{
public:
    // An already computed result (erhe::terrain::make_texture_displacements() of the terrain's current regions), or
    // an empty Texture_displacements to clear. With a job, the first execute also refuses a cancelled job and heights
    // changed since its snapshot, and sets the job's outcome.
    Terrain_texture_coordinates_operation(
        const std::shared_ptr<Terrain>&         terrain,
        erhe::terrain::Texture_displacements&&  displacements,
        const std::shared_ptr<Texture_map_job>& job = {}
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

    // The chunks the last execute or undo rebuilt.
    [[nodiscard]] auto get_rebuilt_chunks() const -> std::size_t;

private:
    void swap  (App_context& context);
    void refuse(Texture_map_job_outcome outcome, const std::string& reason);

    std::shared_ptr<Terrain>             m_terrain;
    // The displacements the terrain does not hold: the new ones before execute, the replaced ones after it.
    erhe::terrain::Texture_displacements m_displacements;
    // The region coordinates the result was made for; a terrain whose regions changed since refuses it.
    std::vector<glm::ivec2>              m_regions;
    bool                                 m_executed{false};
    std::size_t                          m_rebuilt_chunks{0};
    // The generate's job until the first execute sets its outcome.
    std::shared_ptr<Texture_map_job>     m_job;
};

// Sets the changed palette entries and the rule of a terrain (doc/editor/terrain.md "Surface materials").
class Terrain_palette_operation : public Operation
{
public:
    // The change is not empty; the caller checked surface_rule_refusal() and palette_material_refusal().
    Terrain_palette_operation(const std::shared_ptr<Terrain>& terrain, const Terrain_palette_change& change);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

    // The chunks the last execute or undo rebuilt.
    [[nodiscard]] auto get_rebuilt_chunks() const -> std::size_t;

private:
    std::shared_ptr<Terrain> m_terrain;
    Terrain_palette_change   m_change;
    // The changed fields' values execute replaced.
    Terrain_palette_change   m_replaced;
    std::size_t              m_rebuilt_chunks{0};
};

} // namespace editor
