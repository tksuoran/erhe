#include "touch_layout.hpp"

#include <algorithm>

namespace hextiles {

namespace {

constexpr float margin           = 8.0f;
constexpr float bar_height       = 56.0f; // also of the tabs
constexpr float turn_x           = 68.0f;
constexpr float turn_width       = 330.0f;
constexpr float news_x           = 410.0f;
constexpr float least_news_width = 120.0f;

constexpr float end_turn_width   = 130.0f; // in the bar
constexpr float news_button_width = 84.0f;
constexpr float bar_button_height = 48.0f;
constexpr float end_turn_gap     = 16.0f; // to the new reports

constexpr float previous_height   = 48.0f;
constexpr float info_gap          = 8.0f;   // to Previous, Skip and Next below it
constexpr float previous_gap      = 10.0f;  // to the honeycomb below them
constexpr float usual_info_height = 160.0f; // the honeycomb gets smaller for it, down to its least size

// The honeycomb: the hexagons of the outer ring are a bit larger, which closes the gaps that its distance opens in it
constexpr float sine_60             = 0.8660254f;
constexpr float hexagon_gap         = 4.0f;  // inside a ring
constexpr float ring_distance       = 14.0f; // how much farther out the outer ring is than in a map
constexpr float least_hexagon_pitch = 52.0f; // from center to center of the inner ring: 48 dp and the gap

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

// Up from its lower end; returns its height
[[nodiscard]] auto place_honeycomb(Touch_layout& layout, const float x, const float width, const float bottom, const float room) -> float
{
    // width  = 2 (2 sine_60 pitch + ring_distance) + the width of an outer hexagon
    // height = 2 (2 pitch + ring_distance) + the height of one
    constexpr float outer_height_rest = (0.5f * ring_distance) - hexagon_gap;
    const float     widest            = (width - (2.0f * ring_distance) - (outer_height_rest / sine_60)) / ((4.0f * sine_60) + (1.0f / sine_60));
    const float     highest           = (room  - (2.0f * ring_distance) - outer_height_rest) / 5.0f;
    const float     pitch             = std::max(std::min(widest, highest), least_hexagon_pitch);
    const float     outer_height      = get_outer_hexagon_height(pitch);
    const float     height            = (2.0f * ((2.0f * pitch) + ring_distance)) + outer_height;
    const glm::vec2 center            {x + (0.5f * width), bottom - (0.5f * height)};
    const float     comb_width        = (2.0f * ((2.0f * sine_60 * pitch) + ring_distance)) + (outer_height / sine_60);
    layout.honeycomb = make_rectangle(center.x - (0.5f * comb_width), bottom - height, comb_width, height);
    layout.center    = make_hexagon(center, pitch - hexagon_gap);
    for (std::size_t i = 0; i < layout.direction_buttons.size(); ++i) {
        layout.direction_buttons[i] = make_hexagon(center + (pitch * get_ring_offset(2 * i)), pitch - hexagon_gap);
    }
    for (std::size_t i = 0; i < layout.commands.size(); ++i) {
        const float distance = (((i % 2) == 0) ? (2.0f * pitch) : (2.0f * sine_60 * pitch)) + ring_distance;
        layout.commands[i] = make_hexagon(center + (distance * get_ring_offset(i)), outer_height);
    }
    return height;
}

// From the bottom up: what the thumbs press keeps its place at the lower end, and the info region has the rest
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

    const float room             = bottom - top - usual_info_height - info_gap - previous_height - previous_gap;
    const float honeycomb_height = place_honeycomb(layout, x, width, bottom, room);
    const float honeycomb_y      = bottom - honeycomb_height;
    const float previous_y       = honeycomb_y - previous_gap - previous_height;
    const float third_width      = (width - (2.0f * hexagon_gap)) / 3.0f;
    layout.previous = make_rectangle(x,                                        previous_y, third_width, previous_height);
    layout.skip     = make_rectangle(x + third_width + hexagon_gap,            previous_y, third_width, previous_height);
    layout.next     = make_rectangle(x + (2.0f * (third_width + hexagon_gap)), previous_y, third_width, previous_height);
    layout.info     = make_rectangle(x, top, width, previous_y - info_gap - top);
    layout.products = make_rectangle(x, honeycomb_y, width, honeycomb_height);
    layout.list     = make_rectangle(x, top, width, bottom - top);
}

void place_bar(Touch_layout& layout, const Dp_rectangle& safe_area, const float right)
{
    const float x = safe_area.position.x;
    const float y = safe_area.position.y;
    layout.bar_window  = make_rectangle(0.0f, 0.0f, right, y + bar_height);
    layout.menu_button = make_rectangle(x, y, bar_height, bar_height);
    const float button_y = y + (0.5f * (bar_height - bar_button_height));
    layout.end_turn    = make_rectangle(right - margin - end_turn_width, button_y, end_turn_width, bar_button_height);
    layout.news_button = make_rectangle(layout.end_turn.position.x - end_turn_gap - news_button_width, button_y, news_button_width, bar_button_height);
    const float free_right = layout.news_button.position.x - margin;
    const float news_width = free_right - 2.0f - (x + news_x);
    layout.turn = make_rectangle(x + turn_x, y, std::min(turn_width, free_right - (x + turn_x)), bar_height);
    if (news_width >= least_news_width) {
        layout.news = make_rectangle(x + news_x, y, news_width, bar_height);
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
