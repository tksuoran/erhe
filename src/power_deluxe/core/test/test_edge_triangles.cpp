#include "edge_triangles.hpp"

#include <gtest/gtest.h>

namespace power_deluxe::test {

namespace {

constexpr glm::vec2 window{800.0f, 600.0f};
constexpr glm::vec2 map   {4000.0f, 3000.0f};
constexpr float     end = edge_triangle_depth + edge_triangle_half_width; // how near a triangle comes to the end of its edge

enum Edge : std::size_t { top = 0, bottom, left, right };

// The tip and the middle of the base
void expect_triangle(const Edge_triangle& triangle, const glm::vec2 tip, const glm::vec2 base)
{
    EXPECT_EQ(triangle.corners[0], tip);
    EXPECT_EQ(0.5f * (triangle.corners[1] + triangle.corners[2]), base);
    EXPECT_EQ(glm::distance(triangle.corners[1], triangle.corners[2]), 2.0f * edge_triangle_half_width);
}

}

TEST(Edge_triangles, are_in_the_column_and_the_row_of_a_place_in_the_window)
{
    const Edge_triangles triangles = place_edge_triangles(window, {200.0f, 450.0f}, map);
    expect_triangle(triangles[top],    {200.0f, edge_triangle_depth},            {200.0f, 0.0f});
    expect_triangle(triangles[bottom], {200.0f, window.y - edge_triangle_depth}, {200.0f, window.y});
    expect_triangle(triangles[left],   {edge_triangle_depth, 450.0f},            {0.0f, 450.0f});
    expect_triangle(triangles[right],  {window.x - edge_triangle_depth, 450.0f}, {window.x, 450.0f});
}

TEST(Edge_triangles, are_at_the_nearest_end_when_the_place_is_outside)
{
    const Edge_triangles triangles = place_edge_triangles(window, {1200.0f, -70.0f}, map); // to the right and above
    expect_triangle(triangles[top],    {window.x - end, 0.0f},                           {window.x - end, edge_triangle_depth}); // points out of the window
    expect_triangle(triangles[bottom], {window.x - end, window.y - edge_triangle_depth}, {window.x - end, window.y});
    expect_triangle(triangles[left],   {edge_triangle_depth, end},                       {0.0f, end});
    expect_triangle(triangles[right],  {window.x, end},                                  {window.x - edge_triangle_depth, end});

    const Edge_triangles below = place_edge_triangles(window, {300.0f, 700.0f}, map); // only the row is outside
    expect_triangle(below[bottom], {300.0f, window.y},                     {300.0f, window.y - edge_triangle_depth});
    expect_triangle(below[left],   {edge_triangle_depth, window.y - end},  {0.0f, window.y - end});
}

TEST(Edge_triangles, go_the_shorter_way_around_the_map)
{
    // 3700 to the right of the window is 300 to the left of it
    const Edge_triangles far_place = place_edge_triangles(window, {3700.0f, 2990.0f}, map);
    expect_triangle(far_place[left], {0.0f, end},   {edge_triangle_depth, end});
    expect_triangle(far_place[top],  {end, 0.0f},   {end, edge_triangle_depth});
    // A copy that is in the window counts, whichever one is given
    for (const glm::vec2 copy : {glm::vec2{0.0f, 0.0f}, glm::vec2{map.x, -map.y}, glm::vec2{-2.0f * map.x, map.y}}) {
        const Edge_triangles triangles = place_edge_triangles(window, glm::vec2{790.0f, 300.0f} + copy, map);
        expect_triangle(triangles[left], {edge_triangle_depth, 300.0f}, {0.0f, 300.0f});
        expect_triangle(triangles[top],  {window.x - end, edge_triangle_depth}, {window.x - end, 0.0f}); // not into the corner
    }
    // A map smaller than the window
    expect_triangle(place_edge_triangles(window, {790.0f, 300.0f}, {500.0f, 400.0f})[top], {290.0f, edge_triangle_depth}, {290.0f, 0.0f});
}

} // namespace power_deluxe::test
