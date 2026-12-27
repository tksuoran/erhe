#include "touch_layout.hpp"

#include <algorithm>
#include <cmath>

namespace hextiles {

namespace {

constexpr float margin        = 8.0f;
constexpr float narrow_margin = 4.0f;  // of the hexagons at the edges of the panel
constexpr float tab_height    = 40.0f;

constexpr float menu_button_size   = 56.0f; // over the map
constexpr float end_turn_height    = 64.0f;
constexpr float end_turn_distance  = 6.0f;  // up to the products or the list

constexpr float info_gap          = 6.0f;   // to Skip below it
constexpr float skip_gap          = 4.0f;   // to the honeycomb below it
constexpr float usual_info_height = 216.0f; // the card and two units of the hex; a higher honeycomb stops here

// The honeycomb: six large hexagons around the middle, and the commands around these
constexpr float sine_60             = 0.8660254f;
constexpr float hexagon_gap         = 4.0f;  // between the directions
constexpr float ring_gap            = 12.0f; // from the directions to the commands
constexpr float command_share       = 0.74f; // of the height of a command in the pitch of the directions
constexpr float least_command_height = 48.0f;

constexpr float choose_height = 40.0f; // of Previous, Skip and Next

// Three columns of wide hexagons with a flat top, the middle one half a hexagon higher, with hexagon_gap on all sides:
// Previous, Skip and Next, and larger ones for the products of a city
constexpr float column_hexagon_height = 48.0f;
constexpr float column_hexagon_pitch  = column_hexagon_height + hexagon_gap;
constexpr float product_room_limit    = 20.0f; // what the City tab takes from its info region for one more whole row

// The panel at the bottom of a screen that is higher than wide
constexpr float upright_panel_share     = 0.58f;  // of the height of the screen, when a wide panel has use for it
constexpr float narrow_tab_height       = 32.0f;
constexpr float narrow_info_height      = 72.0f;  // a compact card with four values
constexpr float narrow_city_info_height = 108.0f; // and one with the production and the fields
constexpr float narrow_honeycomb_height = 312.0f; // small enough that its corners have room for other buttons
constexpr float corner_drop             = 4.0f;   // of the lower corner buttons below the honeycomb
constexpr float corner_button_width     = 96.0f;
constexpr float corner_button_height    = 48.0f;
constexpr float narrow_skip_height      = 56.0f;
constexpr float wide_honeycomb_height   = 388.0f; // the largest one of a column as wide as the panel at the right

constexpr float page_title_x     = 76.0f;
constexpr float page_back_size   = 56.0f;
constexpr float page_top         = 72.0f; // of the body
constexpr float page_width       = 800.0f;

[[nodiscard]] auto is_upright(const glm::vec2 size) -> bool
{
    return size.y > size.x;
}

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

// Between least_top and bottom, as large as that and the width allow.
// The directions come as close to wanted_y as bottom and usual_top allow.
void place_honeycomb(Touch_layout& layout, const float x, const float width, const float least_top, const float usual_top, const float bottom, const float wanted_y)
{
    // even_distance = 1.5 pitch + rest + half a command: beyond a direction
    // odd_distance  = (pitch + rest + half a command) / sine_60: in the notch between two
    // The width goes to the wider of the two: the odd ones at its middle, or the even ones above and below them; height = 2 even_distance + a command
    constexpr float rest           = ring_gap - (0.5f * hexagon_gap);
    const float     widest_odd     = ((sine_60 * width) - (2.0f * rest)) / (2.0f + (2.0f * command_share));
    const float     widest_even    = (width - (2.0f * sine_60 * rest)) / ((sine_60 * (3.0f + command_share)) + (command_share / sine_60));
    const float     highest        = ((bottom - least_top) - (2.0f * rest)) / (3.0f + (2.0f * command_share));
    const float     pitch          = std::max(std::min({widest_odd, widest_even, highest}), least_command_height / command_share);
    const float     command_height = command_share * pitch;
    const float     even_distance  = (1.5f * pitch) + rest + (0.5f * command_height);
    const float     odd_distance   = (pitch + rest + (0.5f * command_height)) / sine_60;
    const glm::vec2 size           {(2.0f * std::max(odd_distance, sine_60 * even_distance)) + (command_height / sine_60), (2.0f * even_distance) + command_height};
    const glm::vec2 center         {x + (0.5f * width), std::min(std::max(wanted_y, usual_top + (0.5f * size.y)), bottom - (0.5f * size.y))};
    layout.honeycomb = Dp_rectangle{.position = center - (0.5f * size), .size = size};
    layout.center    = make_hexagon(center, pitch - hexagon_gap);
    for (std::size_t i = 0; i < layout.direction_buttons.size(); ++i) {
        layout.direction_buttons[i] = make_hexagon(center + (pitch * get_ring_offset(2 * i)), pitch - hexagon_gap);
    }
    for (std::size_t i = 0; i < layout.commands.size(); ++i) {
        layout.commands[i] = make_hexagon(center + ((((i % 2) == 0) ? even_distance : odd_distance) * get_ring_offset(i)), command_height);
    }
}

// The top is that of the outer columns
[[nodiscard]] auto make_column_hexagon(
    const float x, const float width, const float height, const float top, const int column, const int column_count = product_column_count
) -> Dp_rectangle
{
    // The points of neighbors reach between each other: from center to center it is the width without a point and with the gap of two slanted sides
    const float overlap       = (0.25f * height / sine_60) - (sine_60 * hexagon_gap);
    const float hexagon_width = (width + (static_cast<float>(column_count - 1) * overlap)) / static_cast<float>(column_count);
    const float y             = ((column % 2) == 1) ? (top - (0.5f * (height + hexagon_gap))) : top;
    return make_rectangle(x + (static_cast<float>(column) * (hexagon_width - overlap)), y, hexagon_width, height);
}

// End Turn has the lower left corner on every tab, beside the lowest command
void place_panel(Touch_layout& layout)
{
    const float left   = layout.panel.position.x;
    const float x      = left + margin;
    const float width  = layout.panel.size.x - (2.0f * margin);
    const float top    = layout.panel.position.y + tab_height;
    const float bottom = layout.panel.bottom();

    const float tab_width = layout.panel.size.x / static_cast<float>(touch_tab_count);
    for (std::size_t i = 0; i < touch_tab_count; ++i) {
        layout.tabs[i] = make_rectangle(left + (static_cast<float>(i) * tab_width), layout.panel.position.y, tab_width, tab_height);
    }
    layout.end_turn = make_rectangle(left + narrow_margin, bottom - narrow_margin - end_turn_height, end_turn_height / sine_60, end_turn_height);
    const float tab_bottom = layout.end_turn.position.y - end_turn_distance;

    // Skip stands on the northern hexagon of the honeycomb, and Previous and Next go down beside it
    const float info_rest = info_gap + choose_height + skip_gap;
    const float middle    = layout.panel.position.y + (0.5f * layout.panel.size.y);
    place_honeycomb(
        layout, left + narrow_margin, layout.panel.size.x - (2.0f * narrow_margin),
        top + touch_least_info_height + info_rest, top + usual_info_height + info_rest, bottom, middle
    );
    const float skip_y     = layout.honeycomb.position.y - skip_gap - choose_height;
    const float previous_y = skip_y + (0.5f * (choose_height + hexagon_gap));
    layout.previous = make_column_hexagon(x, width, choose_height, previous_y, 0);
    layout.skip     = make_column_hexagon(x, width, choose_height, previous_y, 1);
    layout.next     = make_column_hexagon(x, width, choose_height, previous_y, 2);
    layout.info     = make_rectangle(x, top, width, skip_y - info_gap - top);

    // The products go on below Previous and Next in the same pattern; all of it is a bit higher when that shows one more whole row
    const float usual_city_y  = skip_y + (0.5f * column_hexagon_pitch);
    const float products_room = tab_bottom - (usual_city_y + column_hexagon_pitch);
    const float row_count     = std::ceil((products_room + hexagon_gap) / column_hexagon_pitch);
    const float missing       = (row_count * column_hexagon_pitch) - hexagon_gap - products_room;
    const float lift          = (missing <= product_room_limit) ? missing : 0.0f;
    const float city_y        = usual_city_y - lift;
    layout.city_previous = make_column_hexagon(x, width, column_hexagon_height, city_y, 0);
    layout.first_product = make_column_hexagon(x, width, column_hexagon_height, city_y, 1);
    layout.city_next     = make_column_hexagon(x, width, column_hexagon_height, city_y, 2);
    layout.city_info     = make_rectangle(x, top, width, layout.first_product.position.y - info_gap - top);
    layout.products      = make_rectangle(x, city_y + column_hexagon_pitch, width, products_room + lift);
    layout.list          = make_rectangle(x, top, width, tab_bottom - top);
}

// Previous, Next and the first product between them, and the products below down to the bottom
void place_products(Touch_layout& layout, const float x, const float width, const float top, const float bottom)
{
    const float city_y = top + (0.5f * column_hexagon_pitch);
    layout.city_previous = make_column_hexagon(x, width, column_hexagon_height, city_y, 0);
    layout.first_product = make_column_hexagon(x, width, column_hexagon_height, city_y, 1);
    layout.city_next     = make_column_hexagon(x, width, column_hexagon_height, city_y, 2);
    const float products_y = city_y + column_hexagon_pitch;
    layout.products      = make_rectangle(x, products_y, width, bottom - products_y);
}

// A tablet: the info regions at the left, the buttons at the right as in the panel at the right
void place_wide_upright_panel(Touch_layout& layout, const float top, const float bottom)
{
    const float column_x     = layout.panel.right() - touch_panel_width;
    const float x            = column_x + margin;
    const float width        = touch_panel_width - (2.0f * margin);
    const float previous_y   = top + info_gap + (0.5f * (choose_height + hexagon_gap));
    layout.previous = make_column_hexagon(x, width, choose_height, previous_y, 0);
    layout.skip     = make_column_hexagon(x, width, choose_height, previous_y, 1);
    layout.next     = make_column_hexagon(x, width, choose_height, previous_y, 2);
    const float honeycomb_top = layout.skip.bottom() + skip_gap;
    place_honeycomb(layout, column_x + narrow_margin, touch_panel_width - (2.0f * narrow_margin), honeycomb_top, honeycomb_top, bottom - narrow_margin, 0.0f);

    const float info_x      = layout.panel.position.x + margin;
    const float info_height = bottom - margin - top;
    layout.info      = make_rectangle(info_x, top, column_x - info_x, info_height);
    layout.city_info = layout.info;
    place_products(layout, x, width, top + info_gap, bottom - margin);
}

// A phone: the info region over the honeycomb, whose upper corners have Previous and Next and the lower left one Skip.
// The thumb of the right hand does not reach the lower right one.
void place_narrow_upright_panel(Touch_layout& layout, const float top, const float bottom)
{
    const float left        = layout.panel.position.x + narrow_margin;
    const float right       = layout.panel.right()    - narrow_margin;
    const float x           = layout.panel.position.x + margin;
    const float width       = layout.panel.size.x - (2.0f * margin);
    const float buttons_top = bottom - corner_drop - narrow_honeycomb_height;
    place_honeycomb(layout, left, right - left, buttons_top, buttons_top, bottom - corner_drop, 0.0f);
    layout.previous = make_rectangle(left, buttons_top, corner_button_width, corner_button_height);
    layout.next     = make_rectangle(right - corner_button_width, buttons_top, corner_button_width, corner_button_height);
    layout.skip     = make_rectangle(left, bottom - narrow_margin - narrow_skip_height, narrow_skip_height / sine_60, narrow_skip_height);
    layout.info     = make_rectangle(x, top, width, buttons_top - info_gap - top);

    layout.city_info = make_rectangle(x, top, width, narrow_city_info_height);
    place_products(layout, x, width, layout.city_info.bottom() + info_gap, bottom - margin);
}

// All six tabs and lists share the width in one row
void place_upright_panel(Touch_layout& layout, const Dp_rectangle& safe_area)
{
    const bool  is_wide      = safe_area.size.x >= touch_wide_panel_width;
    const float row_height   = is_wide ? tab_height : narrow_tab_height;
    const float other_height = tab_height + info_gap + choose_height + skip_gap + narrow_margin; // of a wide one
    const float share_height = upright_panel_share * safe_area.size.y;
    const float height       = is_wide
        ? std::min(other_height + wide_honeycomb_height, std::max(share_height, other_height + narrow_honeycomb_height))
        : (row_height + narrow_info_height + info_gap + narrow_honeycomb_height + corner_drop);
    layout.info_density = is_wide ? Info_density::usual : Info_density::compact;
    layout.panel = make_rectangle(safe_area.position.x, safe_area.bottom() - height, safe_area.size.x, height);

    const float y          = layout.panel.position.y;
    const float cell_width = safe_area.size.x / static_cast<float>(touch_tab_count + touch_list_count);
    layout.lists_window = make_rectangle(layout.panel.position.x, y, static_cast<float>(touch_list_count) * cell_width, row_height);
    for (std::size_t i = 0; i < touch_list_count; ++i) {
        layout.lists[i] = make_rectangle(layout.panel.position.x + (static_cast<float>(i) * cell_width), y, cell_width, row_height);
    }
    for (std::size_t i = 0; i < touch_tab_count; ++i) {
        layout.tabs[i] = make_rectangle(layout.lists_window.right() + (static_cast<float>(i) * cell_width), y, cell_width, row_height);
    }
    const float top    = y + row_height;
    const float bottom = layout.panel.bottom();
    layout.end_turn_place = End_turn_place::map;
    layout.end_turn = make_rectangle(safe_area.right() - narrow_margin - menu_button_size, safe_area.position.y + narrow_margin, menu_button_size, menu_button_size);
    layout.list     = make_rectangle(layout.panel.position.x + margin, top, layout.panel.size.x - (2.0f * margin), bottom - margin - top);
    if (is_wide) {
        place_wide_upright_panel(layout, top, bottom);
    } else {
        place_narrow_upright_panel(layout, top, bottom);
    }
}

// The menu button and End Turn of an upright screen go up beside the camera, as near to the corners as their rounding allows
void place_corner_buttons(Touch_layout& layout, const glm::vec2 screen_size, const Dp_rectangle& safe_area, const Top_edge& edge)
{
    constexpr float corner_gap = 2.0f; // from the points of the hexagon to the rounding
    const float     point      = get_hexagon_point_width(layout.menu_button.size);
    float           inset      = narrow_margin;
    while (inset < edge.corner_radius) {
        const glm::vec2 to_top {edge.corner_radius - (inset + point), edge.corner_radius - inset}; // from the center of the rounding
        const bool      is_free = (to_top.x <= 0.0f) || (glm::length(to_top) <= (edge.corner_radius - corner_gap));
        if (is_free) {
            break;
        }
        inset += 0.5f;
    }
    const auto place = [&safe_area, &edge, inset](Dp_rectangle& button, const float x) -> void {
        const bool is_beside = ((x + button.size.x + narrow_margin) <= edge.cutout_left) || ((x - narrow_margin) >= edge.cutout_right);
        if (is_beside) {
            button.position = glm::vec2{x, std::min(inset, safe_area.position.y + narrow_margin)};
        }
    };
    place(layout.menu_button, std::max(inset, safe_area.position.x + narrow_margin));
    place(layout.end_turn,    std::min(screen_size.x - inset, safe_area.right() - narrow_margin) - layout.end_turn.size.x);
}

void place_page(Touch_layout& layout, const glm::vec2 screen_size, const Dp_rectangle& safe_area)
{
    const float x           = safe_area.position.x;
    const float y           = safe_area.position.y;
    const float wide_width  = safe_area.size.x - (2.0f * margin);
    const float width       = std::min(page_width, wide_width);
    const float body_height = safe_area.size.y - page_top - margin;
    layout.page_window    = make_rectangle(0.0f, 0.0f, screen_size.x, screen_size.y);
    layout.page_back      = make_rectangle(x + margin, y + margin, page_back_size, page_back_size);
    layout.page_title     = make_rectangle(x + page_title_x, y + margin, safe_area.size.x - page_title_x - margin, page_back_size);
    layout.page_body      = make_rectangle(x + (0.5f * (safe_area.size.x - width)), y + page_top, width, body_height);
    layout.wide_page_body = make_rectangle(x + margin, y + page_top, wide_width, body_height);
    layout.page_list      = make_rectangle(x + margin, y, wide_width, safe_area.size.y); // begin_region() keeps the margin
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
        layout.products.position.x, layout.products.size.x, column_hexagon_height, layout.products.position.y + (row * column_hexagon_pitch), (index - 1) % product_column_count
    );
}

auto get_product_height(const int count) -> float
{
    const int row_count = (std::max(0, count - 1) + product_column_count - 1) / product_column_count;
    return std::max(0.0f, (static_cast<float>(row_count) * column_hexagon_pitch) - hexagon_gap);
}

auto get_choice_column_count(const float width) -> int
{
    constexpr float least_width = 500.0f; // of six columns
    return (width >= least_width) ? 6 : product_column_count;
}

auto get_choice_place(const float width, const int index) -> Dp_rectangle
{
    const int   column_count = get_choice_column_count(width);
    const float row          = static_cast<float>(index / column_count);
    return make_column_hexagon(0.0f, width, column_hexagon_height, (0.5f + row) * column_hexagon_pitch, index % column_count, column_count);
}

auto get_choice_height(const float width, const int count) -> float
{
    const int column_count = get_choice_column_count(width);
    const int row_count    = (std::max(0, count) + column_count - 1) / column_count;
    return (row_count == 0) ? 0.0f : (((static_cast<float>(row_count) + 0.5f) * column_hexagon_pitch) - hexagon_gap);
}

auto get_touch_scale(const float display_scale, const glm::vec2 safe_size) -> float
{
    const glm::vec2 least = is_upright(safe_size) ? glm::vec2{touch_least_upright_width, touch_least_upright_height} : glm::vec2{touch_least_width, touch_least_panel_height};
    const float     share = std::min(safe_size.x / least.x, safe_size.y / least.y) / display_scale;
    return display_scale * std::clamp(share, touch_least_scale, 1.0f);
}

auto get_touch_layout(const glm::vec2 screen_size, const Dp_rectangle& safe_area, const std::optional<Top_edge>& top_edge) -> Touch_layout
{
    Touch_layout layout;
    layout.menu_button = make_rectangle(safe_area.position.x + narrow_margin, safe_area.position.y + narrow_margin, menu_button_size, menu_button_size);
    place_page(layout, screen_size, safe_area);
    if (is_upright(safe_area.size)) {
        place_upright_panel(layout, safe_area);
        if (top_edge.has_value()) {
            place_corner_buttons(layout, screen_size, safe_area, top_edge.value());
        }
        const float panel_y = layout.panel.position.y;
        const float below   = std::max({safe_area.position.y, layout.menu_button.bottom(), layout.end_turn.bottom()});
        layout.panel_window = make_rectangle(0.0f, panel_y, screen_size.x, screen_size.y - panel_y);
        layout.map          = make_rectangle(0.0f, 0.0f, screen_size.x, panel_y);
        layout.map_notices  = make_rectangle(0.0f, below, screen_size.x, panel_y - below);
        return layout;
    }
    layout.panel        = make_rectangle(safe_area.right() - touch_panel_width, safe_area.position.y, touch_panel_width, safe_area.size.y);
    const float panel_x = layout.panel.position.x;
    layout.panel_window = make_rectangle(panel_x, 0.0f, screen_size.x - panel_x, screen_size.y);
    place_panel(layout);
    layout.map         = make_rectangle(0.0f, 0.0f, panel_x, screen_size.y);

    const glm::vec2 tab_size = layout.tabs[0].size;
    layout.lists_window = make_rectangle(panel_x - (static_cast<float>(touch_list_count) * tab_size.x), layout.panel.position.y, static_cast<float>(touch_list_count) * tab_size.x, tab_size.y);
    for (std::size_t i = 0; i < touch_list_count; ++i) {
        layout.lists[i] = make_rectangle(layout.lists_window.position.x + (static_cast<float>(i) * tab_size.x), layout.lists_window.position.y, tab_size.x, tab_size.y);
    }
    const float notices_y = layout.lists_window.bottom();
    layout.map_notices = make_rectangle(0.0f, notices_y, panel_x, screen_size.y - notices_y);
    return layout;
}

} // namespace hextiles
