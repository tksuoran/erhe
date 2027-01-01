#pragma once

#include "geometry_graph/nodes/block_part_node.hpp"

#include "erhe_geometry/selection_rule.hpp"

// Rules for the faces or edges that a node takes (doc/editor/geometry_nodes.md "Selections").

namespace editor {

class Selection_node : public Block_part_node
{
public:
    using Block_part_node::Block_part_node;

protected:
    [[nodiscard]] static auto make_result(erhe::geometry::Selection_rule_ptr rule) -> Made;
};

// Everything, as an input without links says.
class Select_all_node : public Selection_node
{
public:
    Select_all_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Select_tag_node : public Selection_node
{
public:
    Select_tag_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Select_normal_node : public Selection_node
{
public:
    Select_normal_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Select_slope_node : public Selection_node
{
public:
    Select_slope_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Select_sharp_node : public Selection_node
{
public:
    Select_sharp_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Select_boundary_node : public Selection_node
{
public:
    Select_boundary_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// The edges where the faces of a meet those of b.
class Select_between_node : public Selection_node
{
public:
    Select_between_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// The edges where the faces of a end.
class Select_outline_node : public Selection_node
{
public:
    Select_outline_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Select_combine_node : public Selection_node
{
public:
    Select_combine_node();

private:
    [[nodiscard]] auto make    () const -> Made override;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
};

} // namespace editor
