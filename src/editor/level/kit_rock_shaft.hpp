#pragma once

#include "level/kit_part_list.hpp"
#include "level/kit_random.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// A standing shaft of rock, a block of the level kit (doc/editor/level_kit_shapes.md "Building blocks").

namespace editor {

class Kit_mesh_builder;

enum class Kit_shaft_row_kind : unsigned int {
    plain = 0,
    lip,  // the shelf of a ledge starts here; the next row is its shelf
    shelf
};

class Kit_rock_shaft_row
{
public:
    float              t      {0.0f}; // nominal height, share of the height
    float              scale  {1.0f}; // reach before the column factors, share of the radius
    float              cut    {0.0f}; // the share a notch cuts on its side
    float              band   {1.0f}; // the bed's own reach: hard beds stand out, soft ones are worn back
    int                stratum{0};    // 0 for a row of the foot, 1 and on up the shaft, -1 for a cap rock's row
    Kit_shaft_row_kind kind   {Kit_shaft_row_kind::plain};
};

// Rows from the flat base up to a fan about an apex, over columns at the back, at the ends of the ledges and evenly between
// them. The strata dip and break, grooves run up, and each ledge sets the face over it back on a part of the turn.
class Kit_rock_shaft
{
public:
    std::span<const Kit_rock_shaft_row> rows{};
    int                                 columns            {12};     // about so many: every ledge's ends and the back have one
    float                               radius             {1.0f};
    float                               height             {2.0f};
    float                               lean               {0.0f};   // drift per meter of height
    float                               roughness          {0.5f};
    float                               ledge_depth        {0.2f};   // share of the reach a ledge sets the face back
    float                               ledge_least_degrees{60.0f};  // around the shaft
    float                               ledge_most_degrees {150.0f};
    float                               top_shift          {1.0f};   // share of the columns' vertical shift the top row takes
    float                               apex_rise          {0.1f};   // over the top row, in meters
    float                               apex_drift         {0.0f};   // the most the apex is off the middle in x and in z
    uint32_t                            shelf_slot         {0};
    uint32_t                            top_slot           {0};
};

// The streams of a shaft.
class Kit_rock_shaft_draws
{
public:
    Kit_random& points; // move vertices
    Kit_random& cells;  // whole draws alone, which decide the topology
    Kit_random& ledges; // where the ledges are, alike at every column count
};

class Kit_rock_shaft_draw_counts
{
public:
    int points{0};
    int cells {0};
};

[[nodiscard]] auto check_kit_rock_shaft(const Kit_rock_shaft& shaft) -> std::string;
[[nodiscard]] auto get_kit_rock_shaft_draw_counts(const Kit_rock_shaft& shaft, Kit_random ledge_draws) -> Kit_rock_shaft_draw_counts;
void add_kit_rock_shaft(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_rock_shaft_draws& draws, const Kit_rock_shaft& shaft);

class Kit_rock_shaft_part : public Kit_part_block
{
public:
    // The rows of the shaft are not read.
    Kit_rock_shaft_part(std::vector<Kit_rock_shaft_row>&& rows, const Kit_rock_shaft& shaft, const Kit_random& points, const Kit_random& cells, const Kit_random& ledges);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;

private:
    std::vector<Kit_rock_shaft_row> m_rows;
    Kit_rock_shaft                  m_shaft;
    Kit_random                      m_points; // before the first draws
    Kit_random                      m_cells;
    Kit_random                      m_ledges;
};

} // namespace editor
