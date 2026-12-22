#include "graph_editor/preview_texture_size.hpp"

#include <gtest/gtest.h>

namespace {

using editor::Preview_visibility;
using editor::choose_preview_texture_size;

constexpr Preview_visibility visible = Preview_visibility::visible;
constexpr Preview_visibility off     = Preview_visibility::off_screen;

TEST(Preview_texture_size, first_texture_is_the_smallest_fitting_class)
{
    EXPECT_EQ(choose_preview_texture_size(0, 10.0f,   visible, 2048), 64);
    EXPECT_EQ(choose_preview_texture_size(0, 64.0f,   visible, 2048), 64);
    EXPECT_EQ(choose_preview_texture_size(0, 64.5f,   visible, 2048), 128);
    EXPECT_EQ(choose_preview_texture_size(0, 1024.0f, visible, 2048), 1024);
    EXPECT_EQ(choose_preview_texture_size(0, 5000.0f, visible, 2048), 2048);
}

TEST(Preview_texture_size, grows_at_once_over_several_classes)
{
    EXPECT_EQ(choose_preview_texture_size(128, 129.0f,  visible, 2048), 256);
    EXPECT_EQ(choose_preview_texture_size(64,  1000.0f, visible, 2048), 1024);
    EXPECT_EQ(choose_preview_texture_size(256, 1440.0f, visible, 2048), 2048);
}

TEST(Preview_texture_size, keeps_the_size_between_the_shrink_threshold_and_the_texture)
{
    EXPECT_EQ(choose_preview_texture_size(1024, 1024.0f, visible, 2048), 1024);
    EXPECT_EQ(choose_preview_texture_size(1024, 410.0f,  visible, 2048), 1024); // above 0.4 * 1024 = 409.6
    EXPECT_EQ(choose_preview_texture_size(1024, 200.0f,  visible, 2048), 256);  // below the threshold
}

TEST(Preview_texture_size, no_change_while_oscillating_around_a_class_boundary)
{
    int size = choose_preview_texture_size(0, 500.0f, visible, 2048);
    EXPECT_EQ(size, 512);
    for (int i = 0; i < 6; ++i) {
        size = choose_preview_texture_size(size, 490.0f, visible, 2048);
        EXPECT_EQ(size, 512);
        size = choose_preview_texture_size(size, 512.0f, visible, 2048);
        EXPECT_EQ(size, 512);
    }
    // 513 grows once, and the next oscillation below it keeps 1024
    size = choose_preview_texture_size(size, 513.0f, visible, 2048);
    EXPECT_EQ(size, 1024);
    size = choose_preview_texture_size(size, 500.0f, visible, 2048);
    EXPECT_EQ(size, 1024);
}

TEST(Preview_texture_size, shrinks_to_the_smallest_class_that_is_not_stretched)
{
    EXPECT_EQ(choose_preview_texture_size(2048, 300.0f, visible, 2048), 512);
    EXPECT_EQ(choose_preview_texture_size(2048, 10.0f,  visible, 2048), 64);
}

TEST(Preview_texture_size, off_screen_never_grows_and_drops_to_the_limit)
{
    EXPECT_EQ(choose_preview_texture_size(128,  1000.0f, off, 2048), 128);
    EXPECT_EQ(choose_preview_texture_size(1024, 1000.0f, off, 2048), 256);
    EXPECT_EQ(choose_preview_texture_size(256,  1000.0f, off, 2048), 256);
    EXPECT_EQ(choose_preview_texture_size(64,   1000.0f, off, 2048), 64);
}

TEST(Preview_texture_size, off_screen_without_a_texture_gets_at_most_the_limit)
{
    EXPECT_EQ(choose_preview_texture_size(0, 1000.0f, off, 2048), 256);
    EXPECT_EQ(choose_preview_texture_size(0, 100.0f,  off, 2048), 128);
}

TEST(Preview_texture_size, device_limit_caps_the_classes)
{
    EXPECT_EQ(choose_preview_texture_size(0,   1500.0f, visible, 512), 512);
    EXPECT_EQ(choose_preview_texture_size(256, 1500.0f, visible, 512), 512);
    EXPECT_EQ(choose_preview_texture_size(512, 1500.0f, visible, 512), 512);
    EXPECT_EQ(choose_preview_texture_size(0,   1500.0f, visible, 16),  64);
    EXPECT_EQ(choose_preview_texture_size(0,   5000.0f, visible, 16384), 2048);
}

TEST(Preview_texture_size, visibility_uses_a_quarter_size_margin)
{
    const editor::Preview_screen_rect clip{0.0f, 0.0f, 1000.0f, 800.0f};
    EXPECT_EQ(editor::get_preview_visibility({100.0f, 100.0f, 300.0f, 300.0f}, clip), visible);
    EXPECT_EQ(editor::get_preview_visibility({-240.0f, 100.0f, -40.0f, 300.0f}, clip), visible);   // margin 50
    EXPECT_EQ(editor::get_preview_visibility({-310.0f, 100.0f, -70.0f, 300.0f}, clip), off);
    EXPECT_EQ(editor::get_preview_visibility({100.0f, 900.0f, 300.0f, 1100.0f}, clip), off);
    EXPECT_EQ(editor::get_preview_visibility({100.0f, 830.0f, 300.0f, 1030.0f}, clip), visible);
}

} // namespace
