#include "touch_layout.hpp"

#include <algorithm>
#include <cmath>

namespace hextiles {

namespace {

constexpr float margin           = 8.0f;
constexpr float bar_height       = 56.0f; // also of the tabs
constexpr float turn_width       = 330.0f;
constexpr float news_gap         = 12.0f; // to the turn
constexpr float least_news_width = 120.0f;

constexpr float news_button_width = 84.0f;
constexpr float bar_button_height = 48.0f;
constexpr float turn_gap         = 16.0f; // to the menu button

constexpr float info_gap          = 8.0f;   // to Skip below it
constexpr float skip_gap          = 10.0f;  // to the honeycomb below it
constexpr float usual_info_height = 216.0f; // the card and two units of the hex; a higher honeycomb stops here
constexpr float low_info_height   = 160.0f; // the honeycomb gets smaller for it, down to its least size
constexpr float end_turn_distance = 8.0f;   // from End Turn up to the command, the product or the list above it

// The honeycomb: the hexagons of the outer ring are a bit larger, which closes the gaps that its distance opens in it
constexpr float sine_60             = 0.8660254f;
constexpr float hexagon_gap         = 4.0f;  // inside a ring
constexpr float ring_distance       = 14.0f; // how much farther out the outer ring is than in a map
constexpr float least_hexagon_pitch = 52.0f; // from center to center of the inner ring: 48 dp and the gap

// Three columns of wide hexagons with a flat top, the middle one half a hexagon higher, with hexagon_gap on all sides:
// Previous, Skip and Next, and the products of a city
constexpr float column_hexagon_height = 48.0f;
constexpr float column_hexagon_pitch  = column_hexagon_height + hexagon_gap;
constexpr float product_room_limit    = 20.0f; // what the City tab takes from its info region for one more whole row

constexpr float page_title_x     = 76.0f;
constexpr float page_top         = 72.0f; // of the body
constexpr float page_width       = 800.0f;

[[nodiscard]] auto make_rectangle(const float x, const float y, const float width, const float height) -> Dp_rectangle
{
    return Dp_rectangle{.position = glm::vec2{x, y}, .size = glm::max(glm::vec2{width, height}, glm::vec2{0.0f})};
}

[[nodiscard]] auto make_hexagon(const glm::vec2 center, const float height) -> Dp_rectangle
{
    const glm::vec2 size{height / sine_60, height};
    return Dp_rectangle{.position = center - (0.5f * size), .size = size};
}

// Of twelve, clockwise from the north; the even ones are the directions of a map
[[nodiscard]] auto get_ring_offset(const std::size_t place) -> glm::vec2
{
    constexpr std::array<glm::vec2, 12> offsets{{
        { 0.0f, -1.0f}, { 0.5f, -sine_60}, { sine_60, -0.5f}, { 1.0f, 0.0f}, { sine_60,  0.5f}, { 0.5f,  sine_60},
        { 0.0f,  1.0f}, {-0.5f,  sine_60}, {-sine_60,  0.5f}, {-1.0f, 0.0f}, {-sine_60, -0.5f}, {-0.5f, -sine_60}
    }};
    return offsets[place];
}

[[nodiscard]] auto get_outer_hexagon_height(const float pitch) -> float
{
    return pitch + (0.5f * ring_distance) - hexagon_gap;
}

// Between least_top and end_turn_limit, which is for the command left of the lowest one: End Turn stands below it and beside the lowest one.
// The directions come as close to wanted_y as that and usual_top allow.
void place_honeycomb(
    Touch_layout& layout, const float x, const float width, const float least_top, const float usual_top, const float end_turn_limit, const float wanted_y
)
{
    // width                       = 2 (2 sine_60 pitch + ring_distance) + the width of an outer hexagon
    // height down to that command = 2 pitch + ring_distance + sine_60 (2 sine_60 pitch + ring_distance) + the height of one
    constexpr float outer_height_rest = (0.5f * ring_distance) - hexagon_gap;
    const float     widest            = (width - (2.0f * ring_distance) - (outer_height_rest / sine_60)) / ((4.0f * sine_60) + (1.0f / sine_60));
    const float     highest           = (end_turn_limit - least_top - ((1.0f + sine_60) * ring_distance) - outer_height_rest) / 4.5f;
    const float     pitch             = std::max(std::min(widest, highest), least_hexagon_pitch);
    const float     outer_height      = get_outer_hexagon_height(pitch);
    const float     height            = (2.0f * ((2.0f * pitch) + ring_distance)) + outer_height;
    const float     lowest_y          = end_turn_limit - (sine_60 * ((2.0f * sine_60 * pitch) + ring_distance)) - (0.5f * outer_height);
    const glm::vec2 center            {x + (0.5f * width), std::min(std::max(wanted_y, usual_top + (0.5f * height)), lowest_y)};
    const float     comb_width        = (2.0f * ((2.0f * sine_60 * pitch) + ring_distance)) + (outer_height / sine_60);
    layout.honeycomb = make_rectangle(center.x - (0.5f * comb_width), center.y - (0.5f * height), comb_width, height);
    layout.center    = make_hexagon(center, pitch - hexagon_gap);
    for (std::size_t i = 0; i < layout.direction_buttons.size(); ++i) {
        layout.direction_buttons[i] = make_hexagon(center + (pitch * get_ring_offset(2 * i)), pitch - hexagon_gap);
    }
    for (std::size_t i = 0; i < layout.commands.size(); ++i) {
        const float distance = (((i % 2) == 0) ? (2.0f * pitch) : (2.0f * sine_60 * pitch)) + ring_distance;
        layout.commands[i] = make_hexagon(center + (distance * get_ring_offset(i)), outer_height);
    }
}

// The top is that of the outer columns
[[nodiscard]] auto make_column_hexagon(const float x, const float width, const float top, const int column) -> Dp_rectangle
{
    // The points of neighbors reach between each other: from center to center it is the width without a point and with the gap of two slanted sides
    constexpr float overlap       = (0.25f * column_hexagon_height / sine_60) - (sine_60 * hexagon_gap);
    const float     hexagon_width = (width + (2.0f * overlap)) / 3.0f;
    const float     y             = (column == 1) ? (top - (0.5f * column_hexagon_pitch)) : top;
    return make_rectangle(x + (static_cast<float>(column) * (hexagon_width - overlap)), y, hexagon_width, column_hexagon_height);
}

// End Turn has the lower left corner on every tab, the honeycomb is as close to the middle as the info region allows
void place_panel(Touch_layout& layout)
{
    const float x      = layout.panel.position.x + margin;
    const float width  = layout.panel.size.x - (2.0f * margin);
    const float top    = layout.panel.position.y + bar_height;
    const float bottom = layout.panel.bottom() - margin;

    const float tab_width = layout.panel.size.x / static_cast<float>(touch_tab_count);
    for (std::size_t i = 0; i < touch_tab_count; ++i) {
        layout.tabs[i] = make_rectangle(layout.panel.position.x + (static_cast<float>(i) * tab_width), layout.panel.position.y, tab_width, bar_height);
    }

    // Skip stands on the northern hexagon of the honeycomb, and Previous and Next go down beside it
    layout.end_turn = make_column_hexagon(x, width, bottom - column_hexagon_height, 0);
    const float tab_bottom = layout.end_turn.position.y - end_turn_distance;
    const float info_rest  = info_gap + column_hexagon_height + skip_gap;
    const float middle     = layout.panel.position.y + (0.5f * layout.panel.size.y);
    place_honeycomb(layout, x, width, top + low_info_height + info_rest, top + usual_info_height + info_rest, tab_bottom, middle);
    const float skip_y     = layout.honeycomb.position.y - skip_gap - column_hexagon_height;
    const float previous_y = skip_y + (0.5f * column_hexagon_pitch);
    layout.previous = make_column_hexagon(x, width, previous_y, 0);
    layout.skip     = make_column_hexagon(x, width, previous_y, 1);
    layout.next     = make_column_hexagon(x, width, previous_y, 2);
    layout.info     = make_rectangle(x, top, width, skip_y - info_gap - top);

    // The products go on below Previous and Next in the same pattern; all of it is a bit higher when that shows one more whole row
    const float products_room = tab_bottom - (previous_y + column_hexagon_pitch);
    const float row_count     = std::ceil((products_room + hexagon_gap) / column_hexagon_pitch);
    const float missing       = (row_count * column_hexagon_pitch) - hexagon_gap - products_room;
    const float lift          = (missing <= product_room_limit) ? missing : 0.0f;
    const float city_y        = previous_y - lift;
    layout.city_previous = make_column_hexagon(x, width, city_y, 0);
    layout.first_product = make_column_hexagon(x, width, city_y, 1);
    layout.city_next     = make_column_hexagon(x, width, city_y, 2);
    layout.city_info     = make_rectangle(x, top, width, layout.first_product.position.y - info_gap - top);
    layout.products      = make_rectangle(x, city_y + column_hexagon_pitch, width, products_room + lift);
    layout.list          = make_rectangle(x, top, width, tab_bottom - top);
}

void place_bar(Touch_layout& layout, const Dp_rectangle& safe_area, const float right)
{
    const float x = safe_area.position.x;
    const float y = safe_area.position.y;
    layout.bar_window  = make_rectangle(0.0f, 0.0f, right, y + bar_height);
    layout.menu_button = make_rectangle(x, y, bar_height, bar_height);
    const float button_y = y + (0.5f * (bar_height - bar_button_height));
    layout.news_button = make_rectangle(right - margin - news_button_width, button_y, news_button_width, bar_button_height);
    const float turn_x     = layout.menu_button.right() + turn_gap;
    const float free_right = layout.news_button.position.x - margin;
    layout.turn = make_rectangle(turn_x, y, std::min(turn_width, free_right - turn_x), bar_height);
    const float news_x     = layout.turn.right() + news_gap;
    const float news_width = free_right - news_x;
    if (news_width >= least_news_width) {
        layout.news = make_rectangle(news_x, y, news_width, bar_height);
    }
}

void place_page(Touch_layout& layout, const glm::vec2 screen_size, const Dp_rectangle& safe_area)
{
    const float x           = safe_area.position.x;
    const float y           = safe_area.position.y;
    const float wide_width  = safe_area.size.x - (2.0f * margin);
    const float width       = std::min(page_width, wide_width);
    const float body_height = safe_area.size.y - page_top - margin;
    layout.page_window    = make_rectangle(0.0f, 0.0f, screen_size.x, screen_size.y);
    layout.page_back      = make_rectangle(x + margin, y + margin, bar_height, bar_height);
    layout.page_title     = make_rectangle(x + page_title_x, y + margin, safe_area.size.x - page_title_x - margin, bar_height);
    layout.page_body      = make_rectangle(x + (0.5f * (safe_area.size.x - width)), y + page_top, width, body_height);
    layout.wide_page_body = make_rectangle(x + margin, y + page_top, wide_width, body_height);
}

}

auto get_hexagon_point_width(const glm::vec2 size) -> float
{
    constexpr float tangent_30 = 0.57735027f;
    return std::min(0.5f * size.x, 0.5f * size.y * tangent_30);
}

auto is_in_hexagon(const glm::vec2 position, const glm::vec2 size, const glm::vec2 point) -> bool
{
    const glm::vec2 half    = 0.5f * size;
    const glm::vec2 offset  = glm::abs(point - (position + half));
    return (offset.y <= half.y) && (offset.x <= (half.x - (get_hexagon_point_width(size) * offset.y / half.y)));
}

auto get_product_place(const Touch_layout& layout, const int index) -> Dp_rectangle
{
    if (index == 0) {
        return layout.first_product;
    }
    const float row = static_cast<float>((index - 1) / product_column_count);
    return make_column_hexagon(
        layout.products.position.x, layout.products.size.x, layout.products.position.y + (row * column_hexagon_pitch), (index - 1) % product_column_count
    );
}

auto get_product_height(const int count) -> float
{
    const int row_count = (std::max(0, count - 1) + product_column_count - 1) / product_column_count;
    return std::max(0.0f, (static_cast<float>(row_count) * column_hexagon_pitch) - hexagon_gap);
}

auto get_touch_scale(const float display_scale, const glm::vec2 safe_size) -> float
{
    const float share = std::min(safe_size.x / touch_least_width, safe_size.y / touch_least_panel_height) / display_scale;
    return display_scale * std::clamp(share, touch_least_scale, 1.0f);
}

auto get_touch_layout(const glm::vec2 screen_size, const Dp_rectangle& safe_area) -> Touch_layout
{
    Touch_layout layout;
    layout.panel        = make_rectangle(safe_area.right() - touch_panel_width, safe_area.position.y, touch_panel_width, safe_area.size.y);
    const float panel_x = layout.panel.position.x;
    layout.panel_window = make_rectangle(panel_x, 0.0f, screen_size.x - panel_x, screen_size.y);
    place_panel(layout);
    place_bar(layout, safe_area, panel_x);
    const float map_y = layout.bar_window.bottom();
    layout.map = make_rectangle(0.0f, map_y, panel_x, screen_size.y - map_y);
    place_page(layout, screen_size, safe_area);
    return layout;
}

} // namespace hextiles
