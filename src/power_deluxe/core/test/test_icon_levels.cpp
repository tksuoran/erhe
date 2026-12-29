#include "icon_levels.hpp"

#include <gtest/gtest.h>

namespace power_deluxe {

TEST(Icon_levels, a_level_has_half_the_size_of_the_one_before)
{
    EXPECT_EQ(get_icon_level_size(0), (glm::ivec2{224, 192}));
    EXPECT_EQ(get_icon_level_size(1), (glm::ivec2{112,  96}));
    EXPECT_EQ(get_icon_level_size(2), (glm::ivec2{ 56,  48}));
    EXPECT_EQ(get_icon_level_size(3), (glm::ivec2{ 28,  24}));
    EXPECT_EQ(get_icon_level_size(4), (glm::ivec2{ 14,  12}));
    EXPECT_EQ(get_icon_level_zoom(0), 16);
    EXPECT_EQ(get_icon_level_zoom(4), 1);
}

TEST(Icon_levels, the_layers_of_all_levels_follow_each_other_without_a_gap)
{
    constexpr int layer_count = 3;
    std::size_t   offset      = 0;
    for (int level = 0; level < icon_level_count; ++level) {
        for (int layer = 0; layer < layer_count; ++layer) {
            EXPECT_EQ(get_icon_byte_offset(layer_count, level, layer), offset) << "level " << level << " layer " << layer;
            offset += get_icon_layer_byte_count(level);
        }
    }
    EXPECT_EQ(get_icon_byte_count(layer_count), offset);
    EXPECT_EQ(get_icon_byte_count(1), std::size_t{4 * 14 * 12 * (256 + 64 + 16 + 4 + 1)});
}

TEST(Icon_levels, a_zoom_takes_the_smallest_level_that_has_its_pixels)
{
    EXPECT_EQ(choose_icon_level( 0.5f), 4); // half size at zoom 1: there is no smaller one
    EXPECT_EQ(choose_icon_level( 1.0f), 4);
    EXPECT_EQ(choose_icon_level( 1.1f), 3);
    EXPECT_EQ(choose_icon_level( 2.0f), 3);
    EXPECT_EQ(choose_icon_level( 4.0f), 2);
    EXPECT_EQ(choose_icon_level( 6.0f), 1);
    EXPECT_EQ(choose_icon_level( 8.0f), 1);
    EXPECT_EQ(choose_icon_level( 8.1f), 0);
    EXPECT_EQ(choose_icon_level(16.0f), 0);
    EXPECT_EQ(choose_icon_level(40.0f), 0); // enlarged
}

} // namespace power_deluxe
