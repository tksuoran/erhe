#pragma once

namespace erhe::geometry::shapes {

// a * b of a grid of vertices or quads; throws std::length_error when a mesh cannot have the corners of that many quads.
[[nodiscard]] auto get_grid_count(int a, int b) -> int;

} // namespace erhe::geometry::shapes
