#pragma once

#include "erhe_geometry/operation/decimate.hpp"
#include "erhe_primitive/enums.hpp"

#include <string>

namespace erhe::geometry { class Geometry; }

namespace editor {

// Decimate of the node and of the Operations window (doc/editor/geometry_nodes.md "Modifiers").
class Decimate_outcome
{
public:
    bool        is_made{false}; // false: refused, or the options keep the source as it is
    std::string refusal;
    std::string warning;        // a ratio that the mesh did not reach
};

// Why the options cannot be used; empty when they can.
[[nodiscard]] auto check_decimate_options(const erhe::geometry::operation::Decimate_options& options) -> std::string;

// Fills the empty destination with the source as normal_style shows it, in fewer triangles with corner normals.
// The options have passed the check.
[[nodiscard]] auto decimate_shown_mesh(
    const erhe::geometry::Geometry&                    source,
    erhe::primitive::Normal_style                      normal_style,
    const erhe::geometry::operation::Decimate_options& options,
    erhe::geometry::Geometry&                          destination
) -> Decimate_outcome;

} // namespace editor
