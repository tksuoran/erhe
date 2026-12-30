#include "touch_drag.hpp"

#include <gtest/gtest.h>

#include <array>

namespace power_deluxe::test {

TEST(Touch_drag, Six_directions)
{
    constexpr std::array<glm::vec2, 6> ways{{{0, -50}, {43, -25}, {43, 25}, {0, 50}, {-43, 25}, {-43, -25}}};
    for (direction_t side = direction_first; side <= direction_last; ++side) {
        Touch_drag drag;
        drag.update(ways[side]);
        EXPECT_EQ(drag.direction, side);
    }
}

TEST(Touch_drag, Adjust_then_cancel)
{
    Touch_drag drag;
    drag.update({0, -10});
    EXPECT_FALSE(drag.direction);
    drag.update({0, -60});
    EXPECT_EQ(drag.direction, direction_north);
    drag.update({54, -32});
    EXPECT_EQ(drag.direction, direction_north_east);
    drag.update({16, -10});
    EXPECT_FALSE(drag.direction);
    drag.update({-54, 32});
    EXPECT_FALSE(drag.direction);
}

TEST(Touch_drag, Crossing_the_start_cancels)
{
    Touch_drag drag;
    drag.update({0, 50});
    drag.update({0, -50});
    EXPECT_FALSE(drag.direction);
}

} // namespace power_deluxe::test
