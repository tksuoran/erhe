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

constexpr float previous_height  = 56.0f;
constexpr float info_gap         = 8.0f; // to Previous and Next below it
constexpr float directions_gap   = 7.0f; // above
constexpr float commands_gap     = 9.0f; // above
constexpr float command_height   = 58.0f;
constexpr float command_spacing  = 4.0f;
constexpr float end_turn_gap     = 12.0f; // above
constexpr float end_turn_height  = 60.0f;
constexpr float products_gap     = 10.0f; // above

constexpr glm::vec2 direction_size    {82.0f, 70.0f};
constexpr float     direction_distance{74.0f}; // from center to center
constexpr float     directions_height = (2.0f * direction_distance) + direction_size.y;
constexpr float     least_direction_scale = 48.0f / direction_size.y; // 56 x 48 dp

constexpr float page_title_x     = 76.0f;
constexpr float page_top         = 72.0f; // of the body
constexpr float page_width       = 800.0f;

[[nodiscard]] auto make_rectangle(const float x, const float y, const float width, const float height) -> Dp_rectangle
{
    return Dp_rectangle{.position = glm::vec2{x, y}, .size = glm::max(glm::vec2{width, height}, glm::vec2{0.0f})};
}

[[nodiscard]] auto get_direction_offset(const int direction) -> glm::vec2
{
    constexpr float sine_60 = 0.8660254f;
    constexpr std::array<glm::vec2, direction_count> offsets{{
        {0.0f, -1.0f}, {sine_60, -0.5f}, {sine_60, 0.5f}, {0.0f, 1.0f}, {-sine_60, 0.5f}, {-sine_60, -0.5f}
    }};
    return offsets[static_cast<std::size_t>(direction)];
}

// From the bottom up: what the thumbs press keeps its place at the lower end, and the info region has the rest
void place_panel(Touch_layout& layout)
{
    const float x      = layout.panel.position.x + margin;
    const float width  = layout.panel.size.x - (2.0f * margin);
    const float top    = layout.panel.position.y + bar_height;
    const float bottom = layout.panel.bottom();

    const float tab_width = layout.panel.size.x / static_cast<float>(touch_tab_count);
    for (std::size_t i = 0; i < touch_tab_count; ++i) {
        layout.tabs[i] = make_rectangle(layout.panel.position.x + (static_cast<float>(i) * tab_width), layout.panel.position.y, tab_width, bar_height);
    }

    layout.end_turn = make_rectangle(x, bottom - margin - end_turn_height, width, end_turn_height);

    const float command_y     = layout.end_turn.position.y - end_turn_gap - command_height;
    const float command_width = (width - (static_cast<float>(touch_command_count - 1) * command_spacing)) / static_cast<float>(touch_command_count);
    for (std::size_t i = 0; i < touch_command_count; ++i) {
        layout.commands[i] = make_rectangle(x + (static_cast<float>(i) * (command_width + command_spacing)), command_y, command_width, command_height);
    }

    // The directions get smaller when the info region would be lower than its least height
    const float for_both         = command_y - commands_gap - directions_gap - previous_height - info_gap - top;
    const float direction_scale  = std::clamp((for_both - touch_least_info_height) / directions_height, least_direction_scale, 1.0f);
    const float scaled_height    = direction_scale * directions_height;
    const float directions_y     = command_y - commands_gap - scaled_height;
    const glm::vec2 center{x + (0.5f * width), directions_y + (0.5f * scaled_height)};
    const glm::vec2 button_size = direction_scale * direction_size;
    const auto place_button = [&center, &button_size](const glm::vec2 offset) -> Dp_rectangle {
        return Dp_rectangle{.position = center + offset - (0.5f * button_size), .size = button_size};
    };
    layout.directions = make_rectangle(x, directions_y, width, scaled_height);
    for (int direction = 0; direction < direction_count; ++direction) {
        layout.direction_buttons[static_cast<std::size_t>(direction)] = place_button(direction_scale * direction_distance * get_direction_offset(direction));
    }
    layout.skip = place_button(glm::vec2{0.0f, 0.0f});

    const float previous_y = directions_y - directions_gap - previous_height;
    const float half_width = 0.5f * (width - margin);
    layout.previous = make_rectangle(x,                       previous_y, half_width, previous_height);
    layout.next     = make_rectangle(x + half_width + margin, previous_y, half_width, previous_height);
    layout.info     = make_rectangle(x, top, width, previous_y - info_gap - top);

    const float products_y = layout.previous.bottom() + products_gap;
    layout.products = make_rectangle(x, products_y, width, layout.end_turn.position.y - end_turn_gap - products_y);
    layout.list     = make_rectangle(x, top, width, layout.end_turn.position.y - margin - top);
}

void place_bar(Touch_layout& layout, const Dp_rectangle& safe_area, const float right)
{
    const float x = safe_area.position.x;
    const float y = safe_area.position.y;
    layout.bar_window  = make_rectangle(0.0f, 0.0f, right, y + bar_height);
    layout.menu_button = make_rectangle(x, y, bar_height, bar_height);
    layout.news_button = make_rectangle(right - 60.0f, y, bar_height, bar_height);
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
