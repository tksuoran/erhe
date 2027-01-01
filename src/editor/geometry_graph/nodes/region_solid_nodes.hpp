#pragma once

#include "geometry_graph/nodes/block_part_node.hpp"

// What is made of 2D regions: solids and functions (doc/editor/geometry_nodes.md "Solids from regions").

namespace editor {

// Kit_region_extrusion_part: a region along an axis of the frame, with holes and a taper.
class Extrude_region_node : public Block_part_node
{
public:
    Extrude_region_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// The signed distance to the outline of a region as a function of the xy plane.
class Region_to_sdf2d_node : public Block_part_node
{
public:
    Region_to_sdf2d_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

} // namespace editor
