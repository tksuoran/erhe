#pragma once

#include "operations/operation.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_resample.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <unordered_set>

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
