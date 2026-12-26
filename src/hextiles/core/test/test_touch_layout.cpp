#include "touch_layout.hpp"

#include <gtest/gtest.h>

#include <array>
#include <vector>

namespace hextiles::test {

namespace {

[[nodiscard]] auto get_layout(const float width, const float height) -> Touch_layout
{
    return get_touch_layout(glm::vec2{width, height}, Dp_rectangle{.position = glm::vec2{0.0f, 0.0f}, .size = glm::vec2{width, height}});
}

void expect_place(const Dp_rectangle& rectangle, const float x, const float y, const float width, const float height)
{
    constexpr float tolerance = 0.01f;
    EXPECT_NEAR(rectangle.position.x, x,      tolerance);
    EXPECT_NEAR(rectangle.position.y, y,      tolerance);
    EXPECT_NEAR(rectangle.size.x,     width,  tolerance);
    EXPECT_NEAR(rectangle.size.y,     height, tolerance);
}

void expect_inside(const Dp_rectangle& inner, const Dp_rectangle& outer)
{
    constexpr float tolerance = 0.01f;
    EXPECT_GE(inner.position.x, outer.position.x - tolerance);
    EXPECT_GE(inner.position.y, outer.position.y - tolerance);
    EXPECT_LE(inner.right(),    outer.right()    + tolerance);
    EXPECT_LE(inner.bottom(),   outer.bottom()   + tolerance);
}

[[nodiscard]] auto get_unit_tab_regions(const Touch_layout& layout) -> std::vector<Dp_rectangle>
{
    std::vector<Dp_rectangle> regions{layout.tabs.begin(), layout.tabs.end()};
    regions.insert(regions.end(), {layout.info, layout.previous, layout.next, layout.directions});
    regions.insert(regions.end(), layout.commands.begin(), layout.commands.end());
    regions.push_back(layout.end_turn);
    return regions;
}

void expect_apart(const std::vector<Dp_rectangle>& regions)
{
    constexpr float tolerance = 0.01f;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        for (std::size_t j = i + 1; j < regions.size(); ++j) {
            const bool is_apart =
                (regions[i].right()  <= regions[j].position.x + tolerance) || (regions[j].right()  <= regions[i].position.x + tolerance) ||
                (regions[i].bottom() <= regions[j].position.y + tolerance) || (regions[j].bottom() <= regions[i].position.y + tolerance);
            EXPECT_TRUE(is_apart) << "regions " << i << " and " << j;
        }
    }
}

}

// doc/plans/hextiles_android.md "Third round: I"
TEST(Touch_layout, draft)
{
    const Touch_layout layout = get_layout(1280.0f, 800.0f);
    expect_place(layout.panel, 920.0f, 0.0f, 360.0f, 800.0f);
    expect_place(layout.map,   0.0f,  56.0f, 920.0f, 744.0f);
    expect_place(layout.bar_window,  0.0f,   0.0f, 920.0f, 56.0f);
    expect_place(layout.menu_button, 0.0f,   0.0f, 56.0f,  56.0f);
    expect_place(layout.turn,        68.0f,  0.0f, 330.0f, 56.0f);
    expect_place(layout.news,        410.0f, 0.0f, 440.0f, 56.0f);
    expect_place(layout.news_button, 860.0f, 0.0f, 56.0f,  56.0f);
    for (std::size_t i = 0; i < layout.tabs.size(); ++i) {
        expect_place(layout.tabs[i],     920.0f + (90.0f * static_cast<float>(i)), 0.0f, 90.0f, 56.0f);
        expect_place(layout.commands[i], 928.0f + (87.0f * static_cast<float>(i)), 662.0f, 83.0f, 58.0f);
    }
    expect_place(layout.info,       928.0f,  56.0f,  344.0f, 308.0f);
    expect_place(layout.previous,   928.0f,  372.0f, 168.0f, 56.0f);
    expect_place(layout.next,       1104.0f, 372.0f, 168.0f, 56.0f);
    expect_place(layout.directions, 928.0f,  435.0f, 344.0f, 218.0f);
    expect_place(layout.skip,       1059.0f, 509.0f, 82.0f,  70.0f); // around 1100, 544
    expect_place(layout.direction_buttons[direction_north],      1059.0f,          435.0f, 82.0f, 70.0f);
    expect_place(layout.direction_buttons[direction_north_east], 1059.0f + 64.09f, 472.0f, 82.0f, 70.0f);
    expect_place(layout.direction_buttons[direction_south_west], 1059.0f - 64.09f, 546.0f, 82.0f, 70.0f);
    expect_place(layout.direction_buttons[direction_south],      1059.0f,          583.0f, 82.0f, 70.0f);
    expect_place(layout.products, 928.0f, 438.0f, 344.0f, 282.0f);
    expect_place(layout.list,     928.0f, 56.0f,  344.0f, 668.0f);
    expect_place(layout.end_turn, 928.0f, 732.0f, 344.0f, 60.0f);
    expect_place(layout.page_back,  8.0f,   8.0f,  56.0f,  56.0f);
    expect_place(layout.page_title, 76.0f,  8.0f,  1196.0f, 56.0f);
    expect_place(layout.page_body,  240.0f, 72.0f, 800.0f, 720.0f);
}

TEST(Touch_layout, info_region_takes_and_gives_the_height)
{
    for (const float height : {612.0f, 700.0f, 1024.0f}) {
        const Touch_layout layout = get_layout(1280.0f, height);
        EXPECT_NEAR(layout.info.size.y, height - 492.0f, 0.01f);
        expect_place(layout.end_turn, 928.0f, height - 68.0f, 344.0f, 60.0f);
        expect_place(layout.skip,     1059.0f, height - 291.0f, 82.0f, 70.0f);
    }
}

TEST(Touch_layout, directions_give_after_the_info_region)
{
    const Touch_layout tablet = get_layout(1024.0f, 600.0f);
    EXPECT_NEAR(tablet.info.size.y, touch_least_info_height, 0.01f);
    EXPECT_NEAR(tablet.directions.size.y, 206.0f, 0.01f);
    const Touch_layout least = get_layout(1024.0f, touch_least_panel_height);
    EXPECT_GE(least.info.size.y, touch_least_info_height - 0.01f);
    EXPECT_GE(least.skip.size.y, 48.0f - 0.01f);
    const Touch_layout lower = get_layout(1024.0f, 450.0f); // outside of what is supported
    EXPECT_NEAR(lower.skip.size.y, 48.0f, 0.01f);
    EXPECT_LT(lower.info.size.y, touch_least_info_height);
}

TEST(Touch_layout, regions_are_apart_and_large_enough)
{
    for (const float width : {1024.0f, 1280.0f, 1366.0f}) {
        for (float height = touch_least_panel_height; height <= 1100.0f; height += 7.0f) {
            const Touch_layout              layout  = get_layout(width, height);
            const std::vector<Dp_rectangle> regions = get_unit_tab_regions(layout);
            expect_apart(regions);
            for (const Dp_rectangle& region : regions) {
                expect_inside(region, layout.panel);
                EXPECT_GE(region.size.x, 48.0f);
                EXPECT_GE(region.size.y, 48.0f);
            }
            for (const Dp_rectangle& button : layout.direction_buttons) {
                expect_inside(button, layout.directions);
                EXPECT_GE(button.size.y, 48.0f - 0.01f);
            }
            EXPECT_EQ(layout.map.right(), layout.panel.position.x);
            EXPECT_GE(layout.products.size.y, 88.0f); // one row of the draft
        }
    }
}

TEST(Touch_layout, bar_without_room_has_no_news)
{
    EXPECT_GT(get_layout(1024.0f, 600.0f).news.size.x, 0.0f);
    const Touch_layout layout = get_layout(900.0f, 600.0f);
    EXPECT_EQ(layout.news.size.x, 0.0f);
    EXPECT_LE(layout.turn.right(), layout.news_button.position.x);
}

TEST(Touch_layout, safe_area)
{
    const Dp_rectangle safe_area{.position = glm::vec2{30.0f, 10.0f}, .size = glm::vec2{1280.0f - 54.0f, 800.0f - 26.0f}};
    const Touch_layout layout = get_touch_layout(glm::vec2{1280.0f, 800.0f}, safe_area);
    std::vector<Dp_rectangle> regions = get_unit_tab_regions(layout);
    regions.insert(regions.end(), {layout.menu_button, layout.turn, layout.news, layout.news_button, layout.page_back, layout.page_title, layout.page_body, layout.wide_page_body});
    for (const Dp_rectangle& region : regions) {
        expect_inside(region, safe_area);
    }
    expect_place(layout.map,          0.0f,   66.0f, 896.0f, 734.0f); // to the edges
    expect_place(layout.panel_window, 896.0f, 0.0f,  384.0f, 800.0f);
    expect_place(layout.page_window,  0.0f,   0.0f,  1280.0f, 800.0f);
}

} // namespace hextiles::test
