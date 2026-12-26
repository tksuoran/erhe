// The screen of another device (doc/erhe/window.md "Screen of another device").
#include "erhe_window/window.hpp"

#include <gtest/gtest.h>

namespace {

using erhe::window::Context_window;
using erhe::window::Emulated_screen;
using erhe::window::fit_emulated_screen;

constexpr Emulated_screen tablet{.size_in_pixels = {1920, 1200}, .scale_factor = 1.5f};

TEST(Emulated_screen, is_kept_where_there_is_room)
{
    EXPECT_EQ(fit_emulated_screen(tablet, {1920, 1200}), tablet);
    EXPECT_EQ(fit_emulated_screen(tablet, {3840, 2160}), tablet);
}

TEST(Emulated_screen, keeps_the_size_in_dp_where_there_is_none)
{
    const Emulated_screen low = fit_emulated_screen(tablet, {3840, 600});
    EXPECT_EQ(low.size_in_pixels, (glm::ivec2{960, 600}));
    EXPECT_FLOAT_EQ(low.scale_factor, 0.75f);
    const Emulated_screen narrow = fit_emulated_screen(tablet, {1280, 1200});
    EXPECT_NEAR(narrow.size_in_pixels.x, 1280, 1);
    EXPECT_NEAR(narrow.size_in_pixels.y, 800, 1);
    EXPECT_FLOAT_EQ(narrow.scale_factor, 1.0f);
}

TEST(Emulated_screen, headless_window_has_its_size_and_scale)
{
    erhe::window::Window_configuration configuration{};
    configuration.mode            = erhe::window::Window_mode::headless;
    configuration.emulated_screen = tablet;
    const Context_window window{configuration};
    EXPECT_EQ(window.get_width(), 1920);
    EXPECT_EQ(window.get_height(), 1200);
    EXPECT_FLOAT_EQ(window.get_scale_factor(), 1.5f);
}

}
