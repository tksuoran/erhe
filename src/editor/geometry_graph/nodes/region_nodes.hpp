#pragma once

#include "geometry_graph/nodes/block_part_node.hpp"

// 2D regions of erhe::geometry (doc/editor/geometry_nodes.md "Regions"). region_from_curve is in region_from_curve_node.hpp.

namespace editor {

class Region_node : public Block_part_node
{
public:
    using Block_part_node::Block_part_node;

protected:
    // The region, or as the refusal why there is none.
    [[nodiscard]] static auto make_result(erhe::geometry::Region_status status, erhe::geometry::Region_2d&& region) -> Made;
    // That of an input without links.
    [[nodiscard]] static auto make_unlinked(const char* input) -> Made;
};

class Region_rectangle_node : public Region_node
{
public:
    Region_rectangle_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Region_circle_node : public Region_node
{
public:
    Region_circle_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Region_ellipse_node : public Region_node
{
public:
    Region_ellipse_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// A rectangle whose ends are half circles.
class Region_slot_node : public Region_node
{
public:
    Region_slot_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Region_polygon_node : public Region_node
{
public:
    Region_polygon_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

// The closed outline of a profile.
class Region_from_profile_node : public Region_node
{
public:
    Region_from_profile_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Region_boolean_node : public Region_node
{
public:
    Region_boolean_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Region_offset_node : public Region_node
{
public:
    Region_offset_node();

private:
    [[nodiscard]] auto make    () const -> Made override;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
};

class Region_fillet_node : public Region_node
{
public:
    Region_fillet_node();

private:
    [[nodiscard]] auto make    () const -> Made override;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
};

class Region_transform_node : public Region_node
{
public:
    Region_transform_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

class Region_simplify_node : public Region_node
{
public:
    Region_simplify_node();

private:
    [[nodiscard]] auto make() const -> Made override;
};

} // namespace editor
