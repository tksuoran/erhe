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

// doc/plans/hextiles_android.md "Third round: I", with the rulings U7 to U12
TEST(Touch_layout, usual_screen)
{
    const Touch_layout layout = get_layout(1280.0f, 800.0f);
    expect_place(layout.panel, 920.0f, 0.0f, 360.0f, 800.0f);
    expect_place(layout.map,   0.0f,   0.0f, 920.0f, 800.0f);
    expect_place(layout.menu_button, 4.0f, 4.0f, 56.0f, 56.0f);
    for (std::size_t i = 0; i < layout.tabs.size(); ++i) {
        expect_place(layout.tabs[i], 920.0f + (90.0f * static_cast<float>(i)), 0.0f, 90.0f, 40.0f);
    }
    EXPECT_NEAR(layout.honeycomb.size.x,       352.0f, 0.1f); // the whole width
    expect_place(layout.lists[0],    740.0f, 0.0f,  90.0f,  40.0f); // the row of the tabs goes on to the left
    expect_place(layout.lists[1],    830.0f, 0.0f,  90.0f,  40.0f);
    expect_place(layout.map_notices, 0.0f,   60.0f, 920.0f, 740.0f);
    expect_place(layout.end_turn,    64.0f,  4.0f,  56.0f,  56.0f);
    EXPECT_NEAR(layout.commands[3].right(),    1276.0f, 0.3f);
    EXPECT_NEAR(layout.commands[9].position.x, 924.0f, 0.3f);
    EXPECT_NEAR(layout.commands[6].bottom(),   layout.honeycomb.bottom(), 0.01f);
    EXPECT_LT  (layout.commands[10].position.x, layout.direction_buttons[5].position.x); // Sentry beyond the direction north west
    EXPECT_LT  (layout.commands[10].position.y, layout.direction_buttons[5].position.y);
    EXPECT_LT  (layout.commands[8].position.x,  layout.direction_buttons[4].position.x); // Go To beyond south west
    EXPECT_GT  (layout.commands[8].bottom(),    layout.direction_buttons[4].bottom());
    EXPECT_NEAR(layout.info.size.y,            216.0f, 0.01f);
    EXPECT_EQ  (layout.previous.size,          (glm::vec2{layout.skip.size.x, 40.0f}));
    EXPECT_NEAR(layout.previous.position.x,    928.0f,  0.01f);
    EXPECT_NEAR(layout.next.right(),           1272.0f, 0.01f);
    expect_place(layout.list,       928.0f, 40.0f,  344.0f, 752.0f);
    expect_place(layout.page_back,  8.0f,   8.0f,  56.0f,  56.0f);
    expect_place(layout.page_title, 76.0f,  8.0f,  1196.0f, 56.0f);
    expect_place(layout.page_body,  240.0f, 72.0f, 800.0f, 720.0f);
    expect_place(layout.page_list,  8.0f,   0.0f,  1264.0f, 800.0f);
}

TEST(Touch_layout, choices_fill_the_width)
{
    const Dp_rectangle first  = get_choice_place(560.0f, 0);
    const Dp_rectangle raised = get_choice_place(560.0f, 1);
    const Dp_rectangle last   = get_choice_place(560.0f, 5);
    const Dp_rectangle below  = get_choice_place(560.0f, 6);
    EXPECT_NEAR(first.position.x,             0.0f,   0.01f);
    EXPECT_NEAR(raised.position.y,            0.0f,   0.01f);
    EXPECT_NEAR(last.right(),                 560.0f, 0.01f);
    EXPECT_NEAR(below.position.y,             first.bottom() + 4.0f, 0.01f);
    EXPECT_NEAR(below.bottom(),               get_choice_height(560.0f, 7), 0.01f);
    EXPECT_GE  (first.size.x,                 96.0f);
    EXPECT_EQ  (get_choice_height(560.0f, 0),         0.0f);
}

// As close to the middle of the panel as the info region above and the edge below allow
TEST(Touch_layout, directions_are_near_the_middle)
{
    const Touch_layout usual = get_layout(1280.0f, 800.0f);
    for (const float height : {620.0f, 800.0f, 1000.0f, 1200.0f}) {
        const Touch_layout layout = get_layout(1280.0f, height);
        const float        center = layout.center.position.y + (0.5f * layout.center.size.y);
        EXPECT_NEAR(layout.honeycomb.size.y, usual.honeycomb.size.y, 0.01f);
        if (height >= 1000.0f) {
            EXPECT_NEAR(center, 0.5f * height, 0.01f);
            EXPECT_GT(layout.info.size.y, 216.0f);
        } else if (height >= 800.0f) {
            EXPECT_GT(center, 0.5f * height);
            EXPECT_NEAR(layout.info.size.y, 216.0f, 0.01f);
        } else {
            EXPECT_NEAR(layout.commands[6].bottom(), height, 0.01f); // the lowest command touches the edge
            EXPECT_GT(layout.info.size.y, touch_least_info_height);
        }
    }
}

TEST(Touch_layout, honeycomb_gives_after_the_info_region)
{
    const Touch_layout low = get_layout(1024.0f, touch_least_panel_height);
    EXPECT_GE(low.info.size.y, touch_least_info_height - 0.01f);
    EXPECT_NEAR(low.commands[6].bottom(), touch_least_panel_height, 0.01f);
    EXPECT_GT(low.direction_buttons[0].size.y, 60.0f);
    EXPECT_LT(low.honeycomb.size.y, get_layout(1280.0f, 800.0f).honeycomb.size.y);
    const Touch_layout lower = get_layout(1024.0f, 400.0f); // outside of what is supported
    EXPECT_NEAR(lower.commands[0].size.y, 48.0f, 0.01f);
    EXPECT_LT(lower.info.size.y, touch_least_info_height);
}

TEST(Touch_layout, hexagons_are_apart_with_a_wider_gap_between_the_rings)
{
    for (const float height : {touch_least_panel_height, 600.0f, 700.0f, 800.0f}) {
        const Touch_layout        layout = get_layout(1280.0f, height);
        std::vector<Dp_rectangle> hexagons{layout.previous, layout.skip, layout.next, layout.center};
        hexagons.insert(hexagons.end(), layout.direction_buttons.begin(), layout.direction_buttons.end());
        hexagons.insert(hexagons.end(), layout.commands.begin(), layout.commands.end());
        for (std::size_t i = 0; i < hexagons.size(); ++i) {
            EXPECT_GE(hexagons[i].size.y, ((i < 3) ? 40.0f : 48.0f) - 0.01f);
            for (std::size_t j = i + 1; j < hexagons.size(); ++j) {
                EXPECT_GT(get_gap(hexagons[i], hexagons[j]), 3.4f) << i << " and " << j << " at " << height;
            }
        }
        float between = 1000.0f;
        for (const Dp_rectangle& direction : layout.direction_buttons) {
            for (const Dp_rectangle& command : layout.commands) {
                between = std::min(between, get_gap(direction, command));
            }
            EXPECT_GT(direction.size.y, layout.commands[0].size.y); // the moves are the large ones
        }
        EXPECT_NEAR(get_gap(layout.direction_buttons[0], layout.direction_buttons[1]), 4.0f, 0.1f);
        EXPECT_NEAR(between, 12.0f, 0.1f);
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
        EXPECT_NEAR(layout.previous.position.y - layout.skip.position.y, 22.0f, 0.01f);
        EXPECT_EQ  (layout.previous.position.y, layout.next.position.y);
        EXPECT_NEAR(get_gap(layout.previous, layout.skip), 4.0f, 0.01f);
        EXPECT_NEAR(get_gap(layout.skip,     layout.next), 4.0f, 0.01f);

        std::vector<Dp_rectangle> cells = get_product_places(layout);
        EXPECT_GE(cells.size(), static_cast<std::size_t>(3.0f * std::floor((layout.panel.bottom() - 8.0f - layout.city_previous.bottom()) / 52.0f))); // that straight columns below Prev would have
        cells.insert(cells.end(), {layout.city_previous, layout.city_next});
        for (std::size_t i = 0; i < cells.size(); ++i) {
            EXPECT_NEAR(cells[i].size.y, 48.0f, 0.01f);
            expect_inside(cells[i], layout.panel);
            EXPECT_LE(cells[i].bottom(), layout.panel.bottom() - 7.99f);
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
    EXPECT_EQ(get_product_places(layout).size(), 28u);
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
        for (float height = touch_least_panel_height; height <= std::min(width, 1100.0f); height += 7.0f) {
            const Touch_layout              layout  = get_layout(width, height);
            const std::vector<Dp_rectangle> regions = get_unit_tab_regions(layout);
            expect_apart(regions);
            for (const Dp_rectangle& region : regions) {
                expect_inside(region, layout.panel);
                EXPECT_GE(region.size.x, 48.0f);
                EXPECT_GE(region.size.y, 40.0f);
            }
            for (std::size_t i = 0; i < layout.commands.size(); ++i) {
                expect_inside(layout.commands[i], (i == disband_place) ? layout.panel : layout.honeycomb);
            }
            EXPECT_NEAR(layout.commands[disband_place].right(),  layout.panel.right()  - 4.0f, 0.01f);
            EXPECT_NEAR(layout.commands[disband_place].bottom(), layout.panel.bottom() - 4.0f, 0.01f);
            expect_inside(layout.menu_button, layout.map);
            expect_apart({layout.menu_button, layout.end_turn, layout.lists_window, layout.map_notices, layout.panel});
            EXPECT_EQ(layout.map.right(), layout.panel.position.x);
            EXPECT_GE(layout.products.size.y, 88.0f); // one row of the draft
        }
    }
}

// A phone in landscape is lower than the panel needs: everything gets smaller until it fits
TEST(Touch_layout, low_screen_has_a_smaller_scale)
{
    EXPECT_EQ(get_touch_scale(1.5f, glm::vec2{1920.0f, 1200.0f}), 1.5f);
    EXPECT_EQ(get_touch_scale(1.5f, glm::vec2{1536.0f, 900.0f}), 1.5f);
    const float scale = get_touch_scale(2.625f, glm::vec2{2340.0f, 1080.0f}); // 891 x 411 dp
    EXPECT_NEAR(1080.0f / scale, touch_least_panel_height, 0.01f);
    EXPECT_GE(get_layout(2340.0f / scale, 1080.0f / scale).info.size.y, touch_least_info_height);
    EXPECT_NEAR(get_touch_scale(2.0f, glm::vec2{2000.0f, 100.0f}), 1.2f, 0.001f); // not smaller than a finger can use
}

TEST(Touch_layout, narrow_screen_has_a_smaller_scale)
{
    const float        scale  = get_touch_scale(1.5f, glm::vec2{900.0f, 880.0f});
    const Touch_layout layout = get_layout(900.0f / scale, 880.0f / scale);
    EXPECT_LT(scale, 1.5f);
    EXPECT_GE(layout.map.size.x, 303.0f);
    expect_apart({layout.menu_button, layout.end_turn, layout.lists_window, layout.panel});
}

// The panel is at the bottom of a screen that is higher than wide
TEST(Touch_layout, upright_screens)
{
    const std::array<glm::vec2, 8> screens{{{360.0f, 680.0f}, {360.0f, 780.0f}, {411.0f, 891.0f}, {427.0f, 800.0f}, {600.0f, 960.0f}, {640.0f, 700.0f}, {640.0f, 800.0f}, {800.0f, 1280.0f}}};
    for (const glm::vec2 screen : screens) {
        const Touch_layout layout = get_layout(screen.x, screen.y);
        SCOPED_TRACE(testing::Message() << screen.x << " x " << screen.y);
        expect_place(layout.panel_window, 0.0f, layout.panel.position.y, screen.x, layout.panel.size.y);
        expect_place(layout.map, 0.0f, 0.0f, screen.x, layout.panel.position.y);
        EXPECT_GE(layout.map.size.y, 200.0f);
        EXPECT_NEAR(layout.lists[0].position.x, 0.0f,     0.01f); // the row of six fills the width
        EXPECT_NEAR(layout.lists_window.right(), layout.tabs[0].position.x, 0.01f);
        EXPECT_NEAR(layout.tabs[3].right(),      screen.x, 0.01f);
        EXPECT_GE  (layout.tabs[0].size.x,       60.0f - 0.01f);
        const bool is_phone = layout.info_density == Info_density::compact;
        EXPECT_EQ  (is_phone, screen.x < 640.0f);
        EXPECT_GE  (layout.info.size.y,          is_phone ? 71.99f : 100.0f);
        EXPECT_GE  (layout.city_info.size.y,     is_phone ? 107.99f : 100.0f);
        EXPECT_EQ  (layout.end_turn.size,        layout.menu_button.size);
        EXPECT_NEAR(layout.end_turn.position.x,  64.0f, 0.01f);
        EXPECT_NEAR(layout.end_turn.position.y,  4.0f, 0.01f);
        expect_inside(layout.end_turn, layout.map);
        expect_apart({layout.menu_button, layout.end_turn, layout.map_notices});
        if (is_phone) { // the thumb needs nothing in the lower right corner
            EXPECT_LE  (layout.panel.size.y,     410.0f);
            EXPECT_NEAR(layout.tabs[0].size.y,   32.0f, 0.01f);
        }
        EXPECT_GE  (layout.info.size.x,          264.0f);
        expect_apart({layout.menu_button, layout.map_notices, layout.panel});

        std::vector<Dp_rectangle> hexagons{layout.previous, layout.skip, layout.next, layout.center};
        hexagons.insert(hexagons.end(), layout.direction_buttons.begin(), layout.direction_buttons.end());
        for (const std::size_t i : {0, 3, 4, 5, 7, 8, 9, 10}) { // the others share the place of one of these
            hexagons.push_back(layout.commands[i]);
        }
        hexagons.push_back(layout.field);
        EXPECT_EQ(layout.commands[1].position,  layout.commands[0].position);
        EXPECT_EQ(layout.commands[11].position, layout.commands[0].position);
        EXPECT_EQ(layout.commands[2].position,  layout.commands[3].position);
        EXPECT_EQ(layout.commands[6].position,  layout.commands[5].position);
        for (const Dp_rectangle& hexagon : hexagons) { // north is the highest one, Disband and Skip are the lowest
            EXPECT_GE(hexagon.position.y, layout.direction_buttons[0].position.y - 0.01f);
            EXPECT_LE(hexagon.bottom(),   layout.commands[disband_place].bottom()           + 0.01f);
        }
        for (const Dp_rectangle& button : {layout.skip, layout.commands[9], layout.commands[5]}) { // Skip, Hide, Demolish and Disband are a row
            EXPECT_NEAR(button.position.y, layout.commands[disband_place].position.y, 0.01f);
        }
        const glm::vec2 middle = layout.center.position + (0.5f * layout.center.size);
        for (const Dp_rectangle& command : layout.commands) { // none straight above, below or beside the directions
            const glm::vec2 offset = glm::abs(command.position + (0.5f * command.size) - middle);
            EXPECT_GT(offset.x, 0.5f * command.size.x);
            EXPECT_GT(offset.y, 0.5f * command.size.y);
        }
        for (const Dp_rectangle& button : {layout.previous, layout.next}) {
            EXPECT_NEAR(button.position.y + (0.5f * button.size.y), middle.y, 0.01f);
        }
        EXPECT_GE  (layout.skip.position.y,      layout.previous.bottom());
        // The commands that are given most touch a direction
        for (const Dp_rectangle& button : {layout.commands[0], layout.commands[3], layout.commands[5], layout.commands[8], layout.commands[9], layout.commands[10]}) {
            float least = 1000.0f;
            for (const Dp_rectangle& direction : layout.direction_buttons) {
                least = std::min(least, get_gap(button, direction));
            }
            EXPECT_NEAR(least, 4.0f * layout.center.size.y / 62.0f, 0.05f);
        }
        for (std::size_t i = 0; i < hexagons.size(); ++i) {
            expect_inside(hexagons[i], layout.panel);
            expect_apart({hexagons[i], layout.info});
            expect_apart({hexagons[i], layout.tabs[0], layout.lists_window});
            EXPECT_GE(hexagons[i].size.y, 40.0f);
            for (std::size_t j = i + 1; j < hexagons.size(); ++j) {
                EXPECT_GT(get_gap(hexagons[i], hexagons[j]), 3.4f) << i << " and " << j;
            }
        }
        std::vector<Dp_rectangle> cells = get_product_places(layout);
        EXPECT_GE(cells.size(), 7u); // two rows
        cells.insert(cells.end(), {layout.city_previous, layout.city_next});
        for (const Dp_rectangle& cell : cells) {
            expect_inside(cell, layout.panel);
            expect_apart({cell, layout.city_info});
            expect_apart({cell, layout.end_turn});
        }
        expect_apart({layout.list, layout.end_turn, layout.tabs[0]});
        EXPECT_GE(layout.list.size.y, 250.0f);
    }
}

TEST(Touch_layout, corners_of_an_upright_honeycomb_meet)
{
    const Touch_layout layout = get_layout(360.0f, 780.0f); // the scale 1
    const float        gap    = 4.0f;
    const auto         corner = [](const Dp_rectangle& hexagon, const float x, const float y) -> glm::vec2 { // x -1, 1: the points; -0.5, 0.5: the ends of the flat sides
        return hexagon.position + (0.5f * hexagon.size) + glm::vec2{0.5f * x * hexagon.size.x, 0.5f * y * hexagon.size.y};
    };
    const auto expect_meet = [gap](const glm::vec2 a, const glm::vec2 b) -> void { EXPECT_NEAR(glm::length(a - b), gap, 0.05f); };
    const Dp_rectangle& north_east = layout.direction_buttons[1];
    const Dp_rectangle& south_east = layout.direction_buttons[2];
    expect_meet(corner(north_east,         0.5f, -1.0f), corner(layout.commands[3],  -1.0f,  0.0f)); // Road
    expect_meet(corner(south_east,         0.5f,  1.0f), corner(layout.commands[0],  -1.0f,  0.0f)); // Capture
    expect_meet(corner(layout.commands[0], 1.0f,  0.0f), corner(layout.commands[disband_place], -0.5f, -1.0f)); // Disband
    expect_meet(corner(layout.commands[3], 1.0f,  0.0f), corner(layout.field,        -0.5f, -1.0f));
}

TEST(Touch_layout, commands_fill_the_slots_at_the_directions_first)
{
    const Touch_layout layout = get_layout(411.0f, 891.0f);
    const auto         fill   = [&layout](const std::vector<std::size_t>& shown, const bool has_field) -> Command_rectangles {
        Command_rectangles homes;
        for (const std::size_t i : shown) {
            homes[i] = layout.commands[i];
        }
        if (has_field) {
            homes[6] = layout.field;
        }
        return fill_command_slots(layout, homes);
    };
    const auto get_far_count = [&layout](const Command_rectangles& places) -> int {
        int count = 0;
        for (std::size_t i = 0; i < places.size(); ++i) {
            for (std::size_t j = i + 1; (j < places.size()) && places[i].has_value(); ++j) {
                EXPECT_FALSE(places[j].has_value() && (places[j].value().position == places[i].value().position)) << i << " and " << j;
            }
            for (std::size_t slot = upright_near_slot_count; (slot < upright_slot_count) && places[i].has_value(); ++slot) {
                count += (places[i].value().position == layout.command_slots[slot].position) ? 1 : 0;
            }
        }
        return count;
    };
    const Command_rectangles field = fill({1, 3, 4, 5, 7, 8, 10}, false); // Plain has the place of Hide
    EXPECT_EQ(get_far_count(field), 0);
    EXPECT_EQ(field[4].value().position, layout.commands[9].position);
    EXPECT_EQ(field[3].value().position, layout.commands[3].position); // the others stay at home
    EXPECT_EQ(field[disband_place].value().position, layout.commands[disband_place].position);
    EXPECT_EQ(get_far_count(fill({1, 3, 4, 5, 7, 8, 10}, true)),    1);
    EXPECT_EQ(get_far_count(fill({1, 3, 4, 5, 7, 8, 9, 10}, true)), 2);
    EXPECT_EQ(get_far_count(fill({3, 4, 5, 7, 8, 10}, true)),       0);
    EXPECT_EQ(get_far_count(fill({0, 1, 7, 8, 10}, false)),         0); // two with one home, as other rules can have
}

// A strip over the whole width is no safe area, but only the camera in its middle takes room
TEST(Touch_layout, corner_buttons_go_up_beside_the_camera)
{
    const glm::vec2    screen{411.4f, 891.4f};
    const Dp_rectangle safe_area{.position = glm::vec2{0.0f, 37.3f}, .size = glm::vec2{screen.x, screen.y - 37.3f}};
    const Touch_layout usual  = get_touch_layout(screen, safe_area);
    const Touch_layout layout = get_touch_layout(screen, safe_area, Top_edge{.cutout_left = 194.3f, .cutout_right = 217.1f, .corner_radius = 41.1f});
    EXPECT_NEAR(usual.menu_button.position.y, 41.3f, 0.01f);
    EXPECT_LT  (layout.menu_button.position.y, 9.0f);
    EXPECT_EQ  (layout.menu_button.position.y, layout.end_turn.position.y);
    EXPECT_NEAR(layout.end_turn.position.x, layout.menu_button.right() + 4.0f, 0.01f);
    EXPECT_LE  (layout.end_turn.right(), 190.3f);
    const float     point = get_hexagon_point_width(layout.menu_button.size);
    const glm::vec2 corner{layout.menu_button.position.x + point, layout.menu_button.position.y};
    EXPECT_LE  (glm::length(glm::vec2{41.1f} - corner), 41.1f); // not cut off by the rounding
    EXPECT_GE  (layout.map_notices.position.y, 37.3f);
    EXPECT_EQ  (layout.panel.position.y, usual.panel.position.y);

    for (const float cutout_left : {20.0f, 80.0f}) { // both stay below a camera over one of them
        const Touch_layout left = get_touch_layout(screen, safe_area, Top_edge{.cutout_left = cutout_left, .cutout_right = cutout_left + 25.0f, .corner_radius = 0.0f});
        EXPECT_NEAR(left.menu_button.position.y, 41.3f, 0.01f);
        EXPECT_NEAR(left.end_turn.position.y,    41.3f, 0.01f);
    }
}

TEST(Touch_layout, upright_phone_keeps_its_scale)
{
    EXPECT_EQ(get_touch_scale(3.0f, glm::vec2{1080.0f, 2160.0f}), 3.0f);
    EXPECT_LT(get_touch_scale(3.0f, glm::vec2{1000.0f, 2160.0f}), 3.0f);
    EXPECT_LT(get_touch_scale(3.0f, glm::vec2{1080.0f, 1900.0f}), 3.0f);
}

TEST(Touch_layout, choices_have_three_columns_when_narrow)
{
    EXPECT_NEAR(get_choice_place(300.0f, 2).right(), 300.0f, 0.01f);
    EXPECT_GE  (get_choice_place(300.0f, 0).size.x,  96.0f);
    EXPECT_NEAR(get_choice_place(300.0f, 6).bottom(), get_choice_height(300.0f, 7), 0.01f);
}

TEST(Touch_layout, safe_area)
{
    const Dp_rectangle safe_area{.position = glm::vec2{30.0f, 10.0f}, .size = glm::vec2{1280.0f - 54.0f, 800.0f - 26.0f}};
    const Touch_layout layout = get_touch_layout(glm::vec2{1280.0f, 800.0f}, safe_area);
    std::vector<Dp_rectangle> regions = get_unit_tab_regions(layout);
    regions.insert(regions.end(), {layout.menu_button, layout.lists_window, layout.end_turn, layout.page_back, layout.page_title, layout.page_body, layout.wide_page_body, layout.page_list});
    for (const Dp_rectangle& region : regions) {
        expect_inside(region, safe_area);
    }
    expect_place(layout.map,          0.0f,   0.0f,  896.0f,  800.0f); // to the edges
    expect_place(layout.panel_window, 896.0f, 0.0f,  384.0f, 800.0f);
    expect_place(layout.page_window,  0.0f,   0.0f,  1280.0f, 800.0f);
}

} // namespace hextiles::test
