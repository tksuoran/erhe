#pragma once

#include "erhe_geometry/region_2d.hpp"

#include <glm/glm.hpp>

#include <string>
#include <vector>

// What the region nodes share (doc/editor/geometry_nodes.md "Regions").

namespace editor {

inline constexpr const char* c_chord_error_tooltip = "The largest distance of an edge from the curve it stands for, in meters: smaller gives more points";
inline constexpr const char* c_edge_name_tooltip   = "A name for all edges of the outline, which later nodes keep; empty: none";

// Empty for a chord error a region takes: a grid unit or more.
[[nodiscard]] auto get_chord_error_refusal(double chord_error) -> std::string;

// Of a closed outline in meters, in either direction; the name is of all edges, empty: none.
[[nodiscard]] auto make_region_outline(std::vector<glm::dvec2>&& points, const std::string& edge_name, erhe::geometry::Region_2d& out_region) -> erhe::geometry::Region_status;

} // namespace editor
