#pragma once

#include "geometry_graph/nodes/block_part_node.hpp"

// A midrib and the leaves along it (doc/editor/geometry_nodes.md "Trees, leaves, rocks and wind").

namespace editor {

// Kit_leaf_arc: a midrib for the nodes below, and places on it.
class Leaf_arc_node : public Block_part_node
{
public:
    Leaf_arc_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_ribbon(): a blade or a stalk.
class Ribbon_node : public Block_part_node
{
public:
    Ribbon_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_frond(): pairs of leaflets on a rachis.
class Frond_node : public Block_part_node
{
public:
    Frond_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// add_kit_pointed_leaf(): a small leaf of six facets.
class Pointed_leaf_node : public Block_part_node
{
public:
    Pointed_leaf_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

} // namespace editor
