#include "touch_layout.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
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
    regions.insert(regions.end(), {layout.info, layout.skip, layout.honeycomb}); // Previous and Next reach between them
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

// The gap along the normals of the sides, which are the same for all of them; negative when they overlap
[[nodiscard]] auto get_gap(const Dp_rectangle& a, const Dp_rectangle& b) -> float
{
    const auto get_reach = [](const Dp_rectangle& hexagon, const glm::vec2 normal) -> float { // from its center to the side
        const glm::vec2 half  = 0.5f * hexagon.size;
        const float     point = get_hexagon_point_width(hexagon.size);
        return std::max(half.x * std::abs(normal.x), ((half.x - point) * std::abs(normal.x)) + (half.y * std::abs(normal.y)));
    };
    const glm::vec2 offset = (b.position + (0.5f * b.size)) - (a.position + (0.5f * a.size));
    float           gap    = -1000.0f;
    for (const glm::vec2 normal : {glm::vec2{0.0f, 1.0f}, glm::vec2{0.8660254f, 0.5f}, glm::vec2{0.8660254f, -0.5f}}) {
        gap = std::max(gap, std::abs(glm::dot(offset, normal)) - get_reach(a, normal) - get_reach(b, normal));
    }
    return gap;
}

// doc/plans/hextiles_android.md "Third round: I", with the rulings U7 to U10
TEST(Touch_layout, usual_screen)
{
    const Touch_layout layout = get_layout(1280.0f, 800.0f);
    expect_place(layout.panel, 920.0f, 0.0f, 360.0f, 800.0f);
    expect_place(layout.map,   0.0f,  56.0f, 920.0f, 744.0f);
    expect_place(layout.bar_window,  0.0f,   0.0f, 920.0f, 56.0f);
    expect_place(layout.menu_button, 0.0f,   0.0f, 56.0f,  56.0f);
    expect_place(layout.end_turn,    72.0f,  4.0f, 130.0f, 48.0f);
    expect_place(layout.turn,        218.0f, 0.0f, 330.0f, 56.0f);
    expect_place(layout.news,        560.0f, 0.0f, 260.0f, 56.0f);
    expect_place(layout.news_button, 828.0f, 4.0f, 84.0f,  48.0f);
    for (std::size_t i = 0; i < layout.tabs.size(); ++i) {
        expect_place(layout.tabs[i],     920.0f + (90.0f * static_cast<float>(i)), 0.0f, 90.0f, 56.0f);
    }
    EXPECT_NEAR(layout.honeycomb.size.x,        344.0f, 0.1f); // the whole width
    EXPECT_NEAR(layout.honeycomb.bottom(),      792.0f, 0.01f);
    EXPECT_NEAR(layout.commands[3].right(),     1272.0f, 0.1f);
    EXPECT_NEAR(layout.commands[9].position.x,  928.0f, 0.1f);
    EXPECT_NEAR(layout.commands[6].bottom(),    792.0f, 0.01f);
    EXPECT_GT  (layout.info.size.y,             290.0f);
    EXPECT_EQ  (layout.previous.size,           (glm::vec2{layout.skip.size.x, 48.0f}));
    EXPECT_NEAR(layout.previous.position.x,     928.0f,  0.01f);
    EXPECT_NEAR(layout.next.right(),            1272.0f, 0.01f);
    expect_place(layout.list,       928.0f, 56.0f,  344.0f, 736.0f);
    expect_place(layout.page_back,  8.0f,   8.0f,  56.0f,  56.0f);
    expect_place(layout.page_title, 76.0f,  8.0f,  1196.0f, 56.0f);
    expect_place(layout.page_body,  240.0f, 72.0f, 800.0f, 720.0f);
}

TEST(Touch_layout, info_region_takes_and_gives_the_height)
{
    const Touch_layout usual = get_layout(1280.0f, 800.0f);
    for (const float height : {700.0f, 1024.0f}) {
        const Touch_layout layout = get_layout(1280.0f, height);
        EXPECT_NEAR(layout.info.size.y,      usual.info.size.y + height - 800.0f, 0.01f);
        EXPECT_NEAR(layout.honeycomb.size.y, usual.honeycomb.size.y, 0.01f);
        EXPECT_NEAR(layout.honeycomb.bottom(), height - 8.0f, 0.01f);
    }
}

TEST(Touch_layout, honeycomb_gives_after_the_info_region)
{
    const Touch_layout tablet = get_layout(1024.0f, 600.0f);
    EXPECT_NEAR(tablet.info.size.y, 160.0f, 0.01f);
    EXPECT_LT(tablet.honeycomb.size.y, get_layout(1280.0f, 800.0f).honeycomb.size.y);
    const Touch_layout lower = get_layout(1024.0f, 450.0f); // outside of what is supported
    EXPECT_NEAR(lower.direction_buttons[0].size.y, 48.0f, 0.01f);
    EXPECT_LT(lower.info.size.y, touch_least_info_height);
}

TEST(Touch_layout, hexagons_are_apart_with_the_wider_gap_between_the_rings)
{
    for (const float height : {touch_least_panel_height, 600.0f, 700.0f, 800.0f}) {
        const Touch_layout        layout = get_layout(1280.0f, height);
        std::vector<Dp_rectangle> hexagons{layout.previous, layout.skip, layout.next, layout.center};
        hexagons.insert(hexagons.end(), layout.direction_buttons.begin(), layout.direction_buttons.end());
        hexagons.insert(hexagons.end(), layout.commands.begin(), layout.commands.end());
        for (std::size_t i = 0; i < hexagons.size(); ++i) {
            EXPECT_GE(hexagons[i].size.y, 48.0f - 0.01f);
            for (std::size_t j = i + 1; j < hexagons.size(); ++j) {
                EXPECT_GT(get_gap(hexagons[i], hexagons[j]), 3.4f) << i << " and " << j << " at " << height;
            }
        }
        float between = 1000.0f;
        for (const Dp_rectangle& direction : layout.direction_buttons) {
            for (const Dp_rectangle& command : layout.commands) {
                between = std::min(between, get_gap(direction, command));
            }
        }
        const float inside = get_gap(layout.commands[0], layout.commands[1]);
        EXPECT_NEAR(inside, 4.0f, 0.1f);
        EXPECT_NEAR(get_gap(layout.direction_buttons[0], layout.direction_buttons[1]), 4.0f, 0.1f);
        EXPECT_GT(between, 2.5f * inside);
    }
}

// The products that can be seen without scrolling
[[nodiscard]] auto get_product_places(const Touch_layout& layout) -> std::vector<Dp_rectangle>
{
    std::vector<Dp_rectangle> places;
    for (int i = 0; i < 40; ++i) {
        const Dp_rectangle place = get_product_place(layout, i);
        if (place.bottom() <= layout.products.bottom() + 0.01f) {
            places.push_back(place);
        }
    }
    return places;
}

TEST(Touch_layout, three_columns_interlock_with_the_same_gap)
{
    for (const float height : {touch_least_panel_height, 600.0f, 700.0f, 800.0f, 1100.0f}) {
        const Touch_layout layout = get_layout(1280.0f, height);
        EXPECT_NEAR(layout.previous.position.y - layout.skip.position.y, 26.0f, 0.01f);
        EXPECT_EQ  (layout.previous.position.y, layout.next.position.y);
        EXPECT_NEAR(get_gap(layout.previous, layout.skip), 4.0f, 0.01f);
        EXPECT_NEAR(get_gap(layout.skip,     layout.next), 4.0f, 0.01f);

        std::vector<Dp_rectangle> cells = get_product_places(layout);
        EXPECT_GE(cells.size(), static_cast<std::size_t>(3.0f * std::floor((layout.honeycomb.size.y + 4.0f) / 52.0f))); // that straight columns below Previous had
        cells.insert(cells.end(), {layout.city_previous, layout.city_next});
        for (std::size_t i = 0; i < cells.size(); ++i) {
            EXPECT_NEAR(cells[i].size.y, 48.0f, 0.01f);
            expect_inside(cells[i], layout.panel);
            EXPECT_GE(cells[i].position.y, layout.city_info.bottom());
            float least = 1000.0f;
            for (std::size_t j = 0; j < cells.size(); ++j) {
                least = (i != j) ? std::min(least, get_gap(cells[i], cells[j])) : least;
            }
            EXPECT_NEAR(least, 4.0f, 0.01f) << i << " at " << height;
        }
        EXPECT_LE(layout.previous.position.y - layout.city_previous.position.y, 20.01f);
    }
}

// The first one on top, then rows from left to right, whose middle is half a hexagon higher
TEST(Touch_layout, products_are_read_from_the_top)
{
    const Touch_layout layout = get_layout(1280.0f, 800.0f);
    EXPECT_EQ(get_product_places(layout).size(), 22u);
    for (int i = 1; i < 27; ++i) {
        const Dp_rectangle place = get_product_place(layout, i);
        EXPECT_NEAR(place.position.y, layout.products.position.y + (52.0f * static_cast<float>((i - 1) / 3)) - (((i - 1) % 3 == 1) ? 26.0f : 0.0f), 0.01f);
        if ((i - 1) % 3 != 0) {
            EXPECT_GT(place.position.x, get_product_place(layout, i - 1).position.x);
        }
    }
    EXPECT_NEAR(get_product_height(27), (9.0f * 52.0f) - 4.0f, 0.01f);
    EXPECT_EQ(get_product_height(0), 0.0f);
    EXPECT_EQ(get_product_height(1), 0.0f);
}

TEST(Touch_layout, a_point_is_in_one_product)
{
    const Touch_layout        layout = get_layout(1024.0f, 600.0f);
    std::vector<Dp_rectangle> cells  = get_product_places(layout);
    cells.insert(cells.end(), {layout.city_previous, layout.city_next});
    for (std::size_t i = 0; i < cells.size(); ++i) {
        for (const glm::vec2 end : {glm::vec2{cells[i].position.x, cells[i].position.y + 24.0f}, glm::vec2{cells[i].right(), cells[i].position.y + 24.0f}}) {
            const glm::vec2 inner = glm::mix(end, cells[i].position + (0.5f * cells[i].size), 0.03f);
            for (std::size_t j = 0; j < cells.size(); ++j) {
                EXPECT_EQ(is_in_hexagon(cells[j].position, cells[j].size, inner), i == j);
            }
        }
    }
}

TEST(Touch_layout, a_point_is_in_one_hexagon)
{
    const Touch_layout layout = get_layout(1280.0f, 800.0f);
    for (std::size_t i = 0; i < layout.commands.size(); ++i) {
        const Dp_rectangle& hexagon = layout.commands[i];
        const glm::vec2     center  = hexagon.position + (0.5f * hexagon.size);
        const float         point   = get_hexagon_point_width(hexagon.size);
        EXPECT_NEAR(point, 0.25f * hexagon.size.x, 0.01f); // a regular one
        for (const glm::vec2 corner : {glm::vec2{hexagon.position.x + point, hexagon.position.y}, glm::vec2{hexagon.right(), center.y}, glm::vec2{hexagon.right() - point, hexagon.bottom()}}) {
            const glm::vec2 inner = glm::mix(corner, center, 0.05f);
            const glm::vec2 outer = glm::mix(corner, center, -0.05f);
            EXPECT_FALSE(is_in_hexagon(hexagon.position, hexagon.size, outer));
            for (std::size_t j = 0; j < layout.commands.size(); ++j) {
                EXPECT_EQ(is_in_hexagon(layout.commands[j].position, layout.commands[j].size, inner), i == j);
            }
        }
        EXPECT_FALSE(is_in_hexagon(hexagon.position, hexagon.size, hexagon.position + glm::vec2{2.0f, 2.0f}));
    }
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
            for (const Dp_rectangle& button : layout.commands) {
                expect_inside(button, layout.honeycomb);
            }
            expect_apart({layout.menu_button, layout.turn, layout.news_button, layout.end_turn});
            EXPECT_EQ(layout.map.right(), layout.panel.position.x);
            EXPECT_GE(layout.products.size.y, 88.0f); // one row of the draft
        }
    }
}

TEST(Touch_layout, bar_without_room_has_no_news)
{
    EXPECT_GT(get_layout(1280.0f, 600.0f).news.size.x, 0.0f);
    EXPECT_EQ(get_layout(1024.0f, 600.0f).news.size.x, 0.0f);
    const Touch_layout layout = get_layout(900.0f, 600.0f);
    EXPECT_EQ(layout.news.size.x, 0.0f);
    EXPECT_LE(layout.turn.right(), layout.news_button.position.x);
}

TEST(Touch_layout, safe_area)
{
    const Dp_rectangle safe_area{.position = glm::vec2{30.0f, 10.0f}, .size = glm::vec2{1280.0f - 54.0f, 800.0f - 26.0f}};
    const Touch_layout layout = get_touch_layout(glm::vec2{1280.0f, 800.0f}, safe_area);
    std::vector<Dp_rectangle> regions = get_unit_tab_regions(layout);
    regions.insert(regions.end(), {layout.menu_button, layout.turn, layout.news, layout.news_button, layout.end_turn, layout.page_back, layout.page_title, layout.page_body, layout.wide_page_body});
    for (const Dp_rectangle& region : regions) {
        expect_inside(region, safe_area);
    }
    expect_place(layout.map,          0.0f,   66.0f, 896.0f, 734.0f); // to the edges
    expect_place(layout.panel_window, 896.0f, 0.0f,  384.0f, 800.0f);
    expect_place(layout.page_window,  0.0f,   0.0f,  1280.0f, 800.0f);
}

} // namespace hextiles::test
