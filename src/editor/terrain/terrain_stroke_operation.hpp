#pragma once

#include "operations/operation.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_brush.hpp"

#include <memory>
#include <optional>
#include <unordered_set>
#include <vector>

namespace editor {

class App_context;
class Terrain;

// Whether the samples already hold the stroke's after side when the operation is made.
enum class Terrain_stroke_application : unsigned int
{
    applied_live = 0, // the stroke wrote them dab by dab: the first execute changes nothing
    not_applied
};

// One terrain stroke of the heights, the surface map, the walkability layer or the color layer (doc/plans/terrain_design.md D8,
// doc/editor/terrain.md "Operations"): execute writes the record's after side, undo its before side, each followed by
// the update of that layer (the collision build for heights, the navigation notification for walkability).
class Terrain_stroke_operation : public Operation
{
public:
    // The record is finished and not empty; the operation is of the record's layer.
    Terrain_stroke_operation(
        const std::shared_ptr<Terrain>& terrain,
        erhe::terrain::Stroke_record&&  record,
        Terrain_operation               operation,
        Terrain_stroke_application      application
    );
    Terrain_stroke_operation(
        const std::shared_ptr<Terrain>&        terrain,
        erhe::terrain::Surface_stroke_record&& record,
        Terrain_operation                      operation,
        Terrain_stroke_application             application
    );
    Terrain_stroke_operation(
        const std::shared_ptr<Terrain>&            terrain,
        erhe::terrain::Walkability_stroke_record&& record,
        Terrain_operation                          operation,
        Terrain_stroke_application                 application
    );
    Terrain_stroke_operation(
        const std::shared_ptr<Terrain>&       terrain,
        erhe::terrain::Color_stroke_record&&  record,
        Terrain_operation                     operation,
        Terrain_stroke_application            application
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    enum class Side : unsigned int { before = 0, after };
    void apply(App_context& context, Side side);
    // Main thread; the terrain is in a scene.
    void notify_navigation_content_changed();

    std::shared_ptr<Terrain>                      m_terrain;
    Terrain_layer                                 m_layer;
    erhe::terrain::Stroke_record                  m_record;         // heights
    erhe::terrain::Surface_stroke_record          m_surface_record; // surface map
    erhe::terrain::Walkability_stroke_record      m_walkability_record; // walkability layer
    erhe::terrain::Color_stroke_record            m_color_record;   // color layer
    Terrain_stroke_application                    m_application;
    std::vector<erhe::terrain::Sample_rectangle>  m_rectangles; // the tiles of the last side written
    // The texture map freshness execute replaced (a height stroke on a terrain with coordinates).
    std::optional<erhe::terrain::Texture_map_freshness> m_replaced_freshness;
};

} // namespace editor
