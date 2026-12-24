#pragma once

#include "geometry_graph/nodes/block_part_node.hpp"

// The pieces of trees, leaves and rocks as parts, and what sets the wind data of parts (doc/editor/geometry_nodes.md
// "Trees, leaves, rocks and wind").

namespace editor {

// add_kit_rock_piece(): a stack of convex strata rings on a flat base.
class Rock_piece_node : public Block_part_node
{
public:
    Rock_piece_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_stone(): a rock whose corners are chamfered, upright or lying on others.
class Stone_node : public Block_part_node
{
public:
    Stone_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_foliage_clump(): a lumpy closed clump of leaves.
class Foliage_clump_node : public Block_part_node
{
public:
    Foliage_clump_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_foliage_tier(): a drooping skirt around a trunk, each column a wind branch.
class Foliage_tier_node : public Block_part_node
{
public:
    Foliage_tier_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_trunk(): rings from a lobed root flare up to a point.
class Trunk_node : public Block_part_node
{
public:
    Trunk_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_stem(): rings through stations up to a low point.
class Stem_node : public Block_part_node
{
public:
    Stem_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_tube(): a tube along a curve.
class Tube_node : public Block_part_node
{
public:
    Tube_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_limb(): a tapered tube through three points.
class Limb_node : public Block_part_node
{
public:
    Limb_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_leaf(): a section swept along a curve and tapered to a point.
class Leaf_node : public Block_part_node
{
public:
    Leaf_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_leaf_shell(): a thin fan over the points of its rim.
class Leaf_shell_node : public Block_part_node
{
public:
    Leaf_shell_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// branch_kit_parts(): parts that sway together about a root.
class Wind_branch_node : public Block_part_node
{
public:
    Wind_branch_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// set_kit_parts_leaf(): how much each point of parts flutters.
class Leaf_coordinate_node : public Block_part_node
{
public:
    Leaf_coordinate_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

} // namespace editor
