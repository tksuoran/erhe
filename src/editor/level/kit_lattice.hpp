#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <span>
#include <vector>

// Lists of points in a plane pattern, blocks of the level kit (doc/editor/level_kit_shapes.md "Building blocks").

namespace editor {

// The points (x, z) of a triangular lattice, the middles of hexagonal cells, whose cells stay within the radius, row after
// row; the middle is always one. The spacing grows by a twentieth until there are at most `most`. Returns the spacing.
[[nodiscard]] auto make_kit_hex_lattice(float radius, float spacing, std::size_t most, std::vector<glm::vec2>& out_points) -> float;

// Lowers y until no point is more than `rise` over one within `reach` of it in x and z.
void limit_kit_rise(std::span<glm::vec3> points, float reach, float rise);

} // namespace editor
