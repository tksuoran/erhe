#include "level/kit_handle_readout.hpp"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

// Tests of the place of a viewport handle's readout (kit_handle_readout.cpp).
namespace {

using editor::Kit_readout_box;
using editor::Kit_readout_line;
using editor::Kit_readout_obstacles;
using editor::Kit_readout_place;

// A handle at (500, 500) with its readout 60 to the right and a line below, 200 wide and 40 high.
[[nodiscard]] auto make_place() -> Kit_readout_place
{
    return Kit_readout_place{
        .box        = {.lo = {560.0f, 505.0f}, .hi = {760.0f, 545.0f}},
        .left_shift = -320.0f,
        .step       = 5.0f,
        .bounds     = {.lo = {0.0f, 0.0f}, .hi = {1000.0f, 1000.0f}}
    };
}

[[nodiscard]] auto is_clear(const Kit_readout_place& place, const glm::vec2& shift, const Kit_readout_obstacles& obstacles) -> bool
{
    const Kit_readout_box box{.lo = place.box.lo + shift, .hi = place.box.hi + shift};
    return std::none_of(obstacles.get_lines().begin(), obstacles.get_lines().end(), [&box](const Kit_readout_line& line) { return editor::is_on_line(box, line); });
}

} // anonymous namespace

TEST(Kit_handle_readout, a_line_is_on_a_box_it_crosses_touches_or_is_inside_of)
{
    const Kit_readout_box box{.lo = {0.0f, 0.0f}, .hi = {10.0f, 4.0f}};
    EXPECT_TRUE (editor::is_on_line(box, {.a = {-5.0f, 2.0f}, .b = {15.0f, 2.0f}}));
    EXPECT_TRUE (editor::is_on_line(box, {.a = {5.0f, -5.0f}, .b = {5.0f, 15.0f}}));
    EXPECT_TRUE (editor::is_on_line(box, {.a = {4.0f, 1.0f}, .b = {5.0f, 2.0f}}));
    EXPECT_TRUE (editor::is_on_line(box, {.a = {3.0f, 3.0f}, .b = {3.0f, 3.0f}}));
    EXPECT_FALSE(editor::is_on_line(box, {.a = {-5.0f, 5.0f}, .b = {15.0f, 5.0f}}));
    EXPECT_FALSE(editor::is_on_line(box, {.a = {-5.0f, 2.0f}, .b = {-1.0f, 2.0f}}));
    EXPECT_FALSE(editor::is_on_line(box, {.a = {-4.0f, 2.0f}, .b = {2.0f, 8.0f}})); // past the corner
}

TEST(Kit_handle_readout, stays_where_it_is_clear)
{
    Kit_readout_obstacles obstacles;
    obstacles.add_line({500.0f, 500.0f}, {500.0f, 400.0f});
    obstacles.add_line({500.0f, 500.0f}, {900.0f, 500.0f}); // 5 above it
    EXPECT_EQ(editor::get_clear_shift(make_place(), obstacles.get_lines()), glm::vec2(0.0f));
}

// Three arms at every turn of the view: one of them is over the place at many, and the text ends clear of all.
TEST(Kit_handle_readout, is_clear_of_three_arms_in_any_view)
{
    const Kit_readout_place place = make_place();
    int moved = 0;
    for (int degrees = 0; degrees < 360; ++degrees) {
        Kit_readout_obstacles obstacles;
        for (const float offset : {0.0f, 100.0f, 215.0f}) {
            const float angle = glm::radians(static_cast<float>(degrees) + offset);
            obstacles.add_line({500.0f, 500.0f}, glm::vec2{500.0f, 500.0f} + (120.0f * glm::vec2{std::cos(angle), std::sin(angle)}));
        }
        const glm::vec2 shift = editor::get_clear_shift(place, obstacles.get_lines());
        EXPECT_TRUE(is_clear(place, shift, obstacles)) << degrees;
        EXPECT_EQ(shift.x, 0.0f) << degrees;
        moved += (shift.y != 0.0f) ? 1 : 0;
    }
    EXPECT_GT(moved, 0);
    EXPECT_LT(moved, 180);
}

TEST(Kit_handle_readout, takes_the_other_side_when_its_own_has_no_room)
{
    const Kit_readout_place place = make_place();
    Kit_readout_obstacles obstacles;
    obstacles.add_line({600.0f, 0.0f}, {600.0f, 1000.0f});
    EXPECT_EQ(editor::get_clear_shift(place, obstacles.get_lines()), glm::vec2(-320.0f, 0.0f));
}

TEST(Kit_handle_readout, stays_when_nothing_in_the_viewport_is_clear)
{
    Kit_readout_place place = make_place();
    place.bounds = {.lo = {550.0f, 500.0f}, .hi = {770.0f, 550.0f}};
    Kit_readout_obstacles obstacles;
    obstacles.add_line({600.0f, 0.0f}, {600.0f, 1000.0f});
    EXPECT_EQ(editor::get_clear_shift(place, obstacles.get_lines()), glm::vec2(0.0f));
}
