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

// Draws a node twice per frame, once per entry of draws, and renders its texture at the chosen size after each frame.
class Drawn_node
{
public:
    void run_frame(const editor::Preview_draw& first, const editor::Preview_draw& second)
    {
        ++frame_number;
        state.note_draw(frame_number, first,  2048);
        state.note_draw(frame_number, second, 2048);
        const int size = state.choose_texture_size(texture_size);
        render_count += (size != texture_size) ? 1 : 0;
        texture_size  = size;
    }

    editor::Preview_draw_state state;
    std::uint64_t              frame_number{0};
    int                        texture_size{0};
    int                        render_count{0};
};

constexpr editor::Preview_draw canvas_draw    {.display_size = 90.0f,   .canvas_size = 180.0f, .visibility = visible};
constexpr editor::Preview_draw panel_draw     {.display_size = 400.0f,  .canvas_size = 400.0f, .visibility = visible};
constexpr editor::Preview_draw off_screen_draw{.display_size = 1400.0f, .canvas_size = 180.0f, .visibility = off};

TEST(Preview_draw_state, texture_fits_the_largest_draw_in_both_orders)
{
    Drawn_node small_first;
    Drawn_node large_first;
    for (int i = 0; i < 8; ++i) {
        small_first.run_frame(canvas_draw, panel_draw);
        large_first.run_frame(panel_draw, canvas_draw);
        for (const Drawn_node* const node : {&small_first, &large_first}) {
            EXPECT_EQ(node->texture_size, 512);
            EXPECT_EQ(node->render_count, 1);
            EXPECT_EQ(node->state.get_draw().display_size, 400.0f);
            EXPECT_EQ(node->state.get_draw().canvas_size, 400.0f); // steady: a change renders again
        }
    }
}

TEST(Preview_draw_state, alternating_order_does_not_oscillate)
{
    Drawn_node node;
    for (int i = 0; i < 8; ++i) {
        node.run_frame(canvas_draw, panel_draw);
        node.run_frame(panel_draw, canvas_draw);
        EXPECT_EQ(node.texture_size, 512);
        EXPECT_EQ(node.state.get_draw().canvas_size, 400.0f);
    }
    EXPECT_EQ(node.render_count, 1);
}

TEST(Preview_draw_state, off_screen_draw_does_not_cap_a_visible_one)
{
    Drawn_node off_first;
    Drawn_node off_last;
    for (int i = 0; i < 4; ++i) {
        off_first.run_frame(off_screen_draw, panel_draw);
        off_last .run_frame(panel_draw, off_screen_draw);
        for (const Drawn_node* const node : {&off_first, &off_last}) {
            EXPECT_EQ(node->texture_size, 512); // neither 256 nor the 1400 of the off-screen draw
            EXPECT_EQ(node->state.get_draw().visibility, visible);
        }
    }
}

TEST(Preview_draw_state, equal_sizes_take_the_same_canvas_size_in_both_orders)
{
    constexpr editor::Preview_draw other{.display_size = 400.0f, .canvas_size = 180.0f, .visibility = visible};
    editor::Preview_draw_state state;
    state.note_draw(1, panel_draw, 2048);
    state.note_draw(1, other,      2048);
    EXPECT_EQ(state.get_draw().canvas_size, 400.0f);
    state.note_draw(2, other,      2048);
    state.note_draw(2, panel_draw, 2048);
    EXPECT_EQ(state.get_draw().canvas_size, 400.0f);
}

TEST(Preview_draw_state, next_frame_forgets_a_draw_that_ended)
{
    Drawn_node node;
    node.run_frame(canvas_draw, panel_draw);
    EXPECT_EQ(node.texture_size, 512);
    node.run_frame(canvas_draw, canvas_draw);
    EXPECT_EQ(node.texture_size, 128);
}

TEST(Preview_draw_state, hidden_node_drops_to_the_limit_until_the_next_draw)
{
    Drawn_node node;
    EXPECT_EQ(node.state.choose_texture_size(0), 128); // not drawn yet
    constexpr editor::Preview_draw zoomed{.display_size = 1440.0f, .canvas_size = 180.0f, .visibility = visible};
    node.run_frame(zoomed, zoomed);
    EXPECT_EQ(node.texture_size, 2048);
    node.state.note_hidden();
    EXPECT_EQ(node.state.choose_texture_size(2048), 256);
    EXPECT_EQ(node.state.choose_texture_size(256),  256);
    EXPECT_EQ(node.state.choose_texture_size(128),  128);
    node.run_frame(zoomed, zoomed);
    EXPECT_EQ(node.texture_size, 2048);
}

} // namespace
