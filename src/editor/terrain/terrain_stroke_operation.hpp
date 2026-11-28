#pragma once

#include "operations/operation.hpp"

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_brush.hpp"

#include <memory>
#include <unordered_set>
#include <vector>

namespace editor {

class App_context;
class Terrain;

// Whether the heights already hold the stroke's after side when the operation is made.
enum class Terrain_stroke_application : unsigned int
{
    applied_live = 0, // the stroke wrote them dab by dab: the first execute changes nothing
    not_applied
};

// One terrain stroke (doc/plans/terrain_design.md D8, doc/editor/terrain.md "Operations"): execute writes the
// record's after side, undo its before side, each followed by update_chunks().
class Terrain_stroke_operation : public Operation
{
public:
    // The record is finished and not empty.
    Terrain_stroke_operation(
        const std::shared_ptr<Terrain>& terrain,
        erhe::terrain::Stroke_record&&  record,
        erhe::terrain::Brush_operation  operation,
        Terrain_stroke_application      application
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    std::shared_ptr<Terrain>                      m_terrain;
    erhe::terrain::Stroke_record                  m_record;
    Terrain_stroke_application                    m_application;
    std::vector<erhe::terrain::Sample_rectangle>  m_rectangles; // the tiles of the last side written
};

} // namespace editor
