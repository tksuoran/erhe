#pragma once

#include "geometry_graph/nodes/block_part_node.hpp"

// Standing rock and ground as parts, and the lists of points they are made of (doc/editor/geometry_nodes.md "Rock faces, ground
// and lattices").

namespace editor {

// add_kit_rock_shaft(): strata over columns, with ledges, on a flat base.
class Rock_shaft_node : public Block_part_node
{
public:
    Rock_shaft_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// make_kit_rock_face(): the points of a face of rock.
class Rock_face_node : public Block_part_node
{
public:
    Rock_face_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_grid_solid(): the solid behind or under a grid of points.
class Grid_solid_node : public Block_part_node
{
public:
    Grid_solid_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// get_kit_loft_lengths(): how long a grid of points is.
class Loft_lengths_node : public Block_part_node
{
public:
    Loft_lengths_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// get_kit_loft_steepest_degrees(): the steepest facet of a loft's rings.
class Loft_slope_node : public Block_part_node
{
public:
    Loft_slope_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// make_kit_hex_lattice(): the middles of hexagonal cells in a circle.
class Hex_lattice_node : public Block_part_node
{
public:
    Hex_lattice_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// limit_kit_rise(): points no more than a rise over their neighbours.
class Limit_rise_node : public Block_part_node
{
public:
    Limit_rise_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

} // namespace editor
