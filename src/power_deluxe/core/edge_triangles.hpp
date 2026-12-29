#pragma once

#include <glm/glm.hpp>

#include <array>

namespace power_deluxe {

// One at an edge of the map window that points toward a place, in pixels from the top left of the window
class Edge_triangle
{
public:
    std::array<glm::vec2, 3> corners; // the tip first
};

using Edge_triangles = std::array<Edge_triangle, 4>; // at the top, the bottom, the left and the right edge

constexpr float edge_triangle_depth      = 11.0f;
constexpr float edge_triangle_half_width = 8.0f;

// The triangles at the top and the bottom are in the column of the place, the others in its row, or at the end of their edge
// that is nearest to it. The map repeats with its size, and the place is the copy that is nearest to the center of the window.
[[nodiscard]] auto place_edge_triangles(glm::vec2 window_size, glm::vec2 place, glm::vec2 map_size) -> Edge_triangles;

} // namespace power_deluxe
