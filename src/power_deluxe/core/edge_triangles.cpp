#include "edge_triangles.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

// Along one axis: the place on the edges that go along it, so that triangles do not meet in a corner
[[nodiscard]] auto get_place_on_edge(const float place, const float window_size) -> float
{
    constexpr float margin = edge_triangle_depth + edge_triangle_half_width;
    return (window_size > (2.0f * margin)) ? std::clamp(place, margin, window_size - margin) : (0.5f * window_size);
}

enum class Tip : unsigned int {
    inside = 0, // it points into the window
    outside
};

[[nodiscard]] auto make_triangle(const glm::vec2 edge, const glm::vec2 inward, const Tip tip) -> Edge_triangle
{
    const glm::vec2 along = edge_triangle_half_width * glm::vec2{inward.y, inward.x};
    const glm::vec2 inner = edge + (edge_triangle_depth * inward);
    const glm::vec2 base  = (tip == Tip::outside) ? inner : edge;
    return Edge_triangle{.corners = {(tip == Tip::outside) ? edge : inner, base - along, base + along}};
}

}

auto place_edge_triangles(const glm::vec2 window_size, const glm::vec2 place, const glm::vec2 map_size) -> Edge_triangles
{
    const glm::vec2 center  = 0.5f * window_size;
    const glm::vec2 nearest = place - (map_size * glm::round((place - center) / map_size));
    const float     x       = get_place_on_edge(nearest.x, window_size.x);
    const float     y       = get_place_on_edge(nearest.y, window_size.y);
    return Edge_triangles{
        make_triangle(glm::vec2{x, 0.0f},          glm::vec2{ 0.0f,  1.0f}, (nearest.y < 0.0f) ? Tip::outside : Tip::inside),
        make_triangle(glm::vec2{x, window_size.y}, glm::vec2{ 0.0f, -1.0f}, (nearest.y > window_size.y) ? Tip::outside : Tip::inside),
        make_triangle(glm::vec2{0.0f, y},          glm::vec2{ 1.0f,  0.0f}, (nearest.x < 0.0f) ? Tip::outside : Tip::inside),
        make_triangle(glm::vec2{window_size.x, y}, glm::vec2{-1.0f,  0.0f}, (nearest.x > window_size.x) ? Tip::outside : Tip::inside)
    };
}

} // namespace power_deluxe
