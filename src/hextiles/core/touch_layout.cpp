#include "touch_layout.hpp"

#include <algorithm>
#include <cmath>

namespace hextiles {

namespace {

constexpr float margin        = 8.0f;
constexpr float narrow_margin = 4.0f;  // of the hexagons at the edges of the panel
constexpr float tab_height    = 40.0f;

constexpr float menu_button_size   = 56.0f; // over the map
constexpr float disband_height     = 56.0f;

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
constexpr float narrow_tab_height       = 32.0f;
constexpr float narrow_info_height      = 72.0f;  // a compact card with four values
constexpr float narrow_city_info_height = 108.0f; // and one with the production and the fields
constexpr float least_wide_height       = 300.0f; // enough for the products and the reports

// Previous and Next at the left and the right of the directions, the commands around them (at the scale 1)
constexpr float upright_honeycomb_width   = 358.0f;
constexpr float upright_honeycomb_top     = 97.0f;  // from the middle of the directions up
constexpr float upright_honeycomb_bottom  = 116.0f;
constexpr float upright_direction_pitch   = 66.0f;
constexpr float upright_command_height    = 48.0f;
constexpr float upright_above_height      = 40.0f;  // of the two commands over Previous and Next
constexpr float upright_edge              = 1.0f;   // of the panel: only the points of hexagons come so close
constexpr float upright_next_height       = 40.0f;
constexpr float upright_next_width        = 96.0f;  // its point is in the notch between two directions
constexpr float largest_upright_width     = 420.0f; // the buttons grow with the panel up to here
constexpr float least_wide_info_width     = 280.0f;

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
    layout.field = layout.commands[6];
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
    const float tab_bottom = bottom - margin;

    // Skip stands on the northern hexagon of the honeycomb, and Previous and Next go down beside it
    const float info_rest = info_gap + choose_height + skip_gap;
    const float middle    = layout.panel.position.y + (0.5f * layout.panel.size.y);
    place_honeycomb(
        layout, left + narrow_margin, layout.panel.size.x - (2.0f * narrow_margin),
        top + touch_least_info_height + info_rest, top + usual_info_height + info_rest, bottom, middle
    );
    const float disband_width = disband_height / sine_60;
    layout.commands[disband_place] = make_rectangle(layout.panel.right() - narrow_margin - disband_width, bottom - narrow_margin - disband_height, disband_width, disband_height);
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

// Nothing is straight above or below the directions, and only Previous and Next are straight beside them.
// No button is higher than the direction north or lower than Skip and Disband in the lower corners.
void place_upright_honeycomb(Touch_layout& layout, const float x, const float width, const float bottom)
{
    // From the middle of the directions. The corners meet as in one honeycomb: the side of a button begins at the corner of its neighbor,
    // with hexagon_gap between them. The row of notch and corner is then a straight one.
    constexpr glm::vec2 notch { 53.12f,  92.0f}; // between south and the direction beside it
    constexpr glm::vec2 side  {106.23f,  66.0f}; // from the outer corner of that direction
    constexpr glm::vec2 corner{151.26f,  92.0f}; // from the outer corner of side
    constexpr glm::vec2 upper {106.23f, -66.0f}; // side at the top
    constexpr glm::vec2 above {149.0f,  -44.0f}; // from the outer corner of upper, over Previous or Next, which leave it less height
    constexpr std::array<glm::vec2, touch_command_count> command_offsets{{
        { side  .x, side  .y}, // Capture
        { side  .x, side  .y}, // Fortress: not on a city, where a unit captures
        { upper .x, upper .y}, // Bridge: on water, where no road is built
        { upper .x, upper .y}, // Road
        {-above .x, above .y}, // Plain
        { notch .x, notch .y}, // Demolish
        { notch .x, notch .y}, // Fire At: who builds does not fire
        { corner.x, corner.y}, // Disband
        {-side  .x, side  .y}, // Go To
        {-notch .x, notch .y}, // Hide, Load
        {-upper .x, upper .y}, // Sentry
        { side  .x, side  .y}  // Unload: a carried unit captures and builds nothing
    }};
    const float     scale     = std::min(width, largest_upright_width) / upright_honeycomb_width;
    const glm::vec2 center    {x + (0.5f * width), bottom - (scale * upright_honeycomb_bottom)};
    const float     half      = 0.5f * scale * upright_honeycomb_width;
    const float     direction = scale * (upright_direction_pitch - hexagon_gap);
    const float     command   = scale * upright_command_height;
    layout.honeycomb = make_rectangle(center.x - half, center.y - (scale * upright_honeycomb_top), 2.0f * half, scale * (upright_honeycomb_top + upright_honeycomb_bottom));
    layout.center    = make_hexagon(center, direction);
    for (std::size_t i = 0; i < layout.direction_buttons.size(); ++i) {
        layout.direction_buttons[i] = make_hexagon(center + (scale * upright_direction_pitch * get_ring_offset(2 * i)), direction);
    }
    for (std::size_t i = 0; i < layout.commands.size(); ++i) {
        layout.commands[i] = make_hexagon(center + (scale * command_offsets[i]), command);
    }
    layout.commands[4] = make_hexagon(center + (scale * command_offsets[4]), scale * upright_above_height);
    layout.field    = make_hexagon(center + (scale * above), scale * upright_above_height);
    constexpr std::array<glm::vec2, upright_slot_count> slot_offsets{{ // those that touch a direction first
        {side.x, side.y}, {upper.x, upper.y}, {-notch.x, notch.y}, {notch.x, notch.y}, {-above.x, above.y}, {above.x, above.y}
    }};
    for (std::size_t i = 0; i < slot_offsets.size(); ++i) {
        layout.command_slots[i] = make_hexagon(center + (scale * slot_offsets[i]), (i < upright_near_slot_count) ? command : (scale * upright_above_height));
    }
    const glm::vec2 next_size = scale * glm::vec2{upright_next_width, upright_next_height};
    layout.previous = make_rectangle(center.x - half,               center.y - (0.5f * next_size.y), next_size.x, next_size.y);
    layout.next     = make_rectangle(center.x + half - next_size.x, center.y - (0.5f * next_size.y), next_size.x, next_size.y);
    layout.skip     = make_hexagon(center + (scale * glm::vec2{-corner.x, corner.y}), command);
    layout.command_display = Command_display::possible;
}

[[nodiscard]] auto get_upright_honeycomb_height(const float width) -> float
{
    return (upright_honeycomb_top + upright_honeycomb_bottom) * std::min(width, largest_upright_width) / upright_honeycomb_width;
}

// A tablet: the info regions at the left, the buttons or the products at the right
void place_wide_upright_panel(Touch_layout& layout, const float column_width, const float top, const float bottom)
{
    const float column_x = layout.panel.right() - column_width;
    place_upright_honeycomb(layout, column_x + upright_edge, column_width - (2.0f * upright_edge), bottom - narrow_margin);

    const float info_x = layout.panel.position.x + margin;
    layout.info      = make_rectangle(info_x, top, column_x - info_x, bottom - margin - top);
    layout.city_info = layout.info;
    place_products(layout, column_x + margin, column_width - (2.0f * margin), top + info_gap, bottom - margin);
}

// A phone: the info region over the buttons
void place_narrow_upright_panel(Touch_layout& layout, const float top, const float bottom)
{
    const float x     = layout.panel.position.x + margin;
    const float width = layout.panel.size.x - (2.0f * margin);
    place_upright_honeycomb(layout, layout.panel.position.x + upright_edge, layout.panel.size.x - (2.0f * upright_edge), bottom - narrow_margin);
    layout.info      = make_rectangle(x, top, width, layout.honeycomb.position.y - info_gap - top);
    layout.city_info = make_rectangle(x, top, width, narrow_city_info_height);
    place_products(layout, x, width, layout.city_info.bottom() + info_gap - 1.0f, bottom - narrow_margin); // two rows on the narrowest screen
}

// All six tabs and lists share the width in one row
void place_upright_panel(Touch_layout& layout, const Dp_rectangle& safe_area)
{
    const bool  is_wide      = safe_area.size.x >= touch_wide_panel_width;
    const float row_height   = is_wide ? tab_height : narrow_tab_height;
    const float column_width = is_wide
        ? std::clamp(safe_area.size.x - least_wide_info_width, touch_panel_width, largest_upright_width + (2.0f * upright_edge))
        : safe_area.size.x;
    const float buttons_height = info_gap + get_upright_honeycomb_height(column_width - (2.0f * upright_edge)) + narrow_margin;
    const float height         = is_wide ? std::max(row_height + buttons_height, least_wide_height) : (row_height + narrow_info_height + buttons_height);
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
    layout.list = make_rectangle(layout.panel.position.x + margin, top, layout.panel.size.x - (2.0f * margin), bottom - margin - top);
    if (is_wide) {
        place_wide_upright_panel(layout, column_width, top, bottom);
    } else {
        place_narrow_upright_panel(layout, top, bottom);
    }
}

// The menu button and End Turn of an upright screen go up beside the camera together, as near to the corner as its rounding allows
void place_corner_buttons(Touch_layout& layout, const Dp_rectangle& safe_area, const Top_edge& edge)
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
    const float x         = std::max(inset, safe_area.position.x + narrow_margin);
    const float right     = x + layout.end_turn.right() - layout.menu_button.position.x;
    const bool  is_beside = ((right + narrow_margin) <= edge.cutout_left) || ((x - narrow_margin) >= edge.cutout_right);
    if (is_beside) {
        const glm::vec2 offset = glm::vec2{x, std::min(inset, safe_area.position.y + narrow_margin)} - layout.menu_button.position;
        layout.menu_button.position += offset;
        layout.end_turn   .position += offset;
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

auto fill_command_slots(const Touch_layout& layout, const Command_rectangles& homes) -> Command_rectangles
{
    Command_rectangles out;
    const auto is_taken = [&out](const Dp_rectangle& slot) -> bool {
        return std::any_of(out.begin(), out.end(), [&slot](const std::optional<Dp_rectangle>& other) -> bool { return other.has_value() && (other.value().position == slot.position); });
    };
    const auto is_far = [&layout](const Dp_rectangle& place) -> bool {
        return std::any_of(layout.command_slots.begin() + upright_near_slot_count, layout.command_slots.end(), [&place](const Dp_rectangle& slot) -> bool { return slot.position == place.position; });
    };
    for (std::size_t i = 0; i < homes.size(); ++i) {
        if (homes[i].has_value() && !is_far(homes[i].value()) && !is_taken(homes[i].value())) {
            out[i] = homes[i];
        }
    }
    const float middle = layout.center.position.x;
    for (std::size_t i = 0; i < homes.size(); ++i) {
        if (!homes[i].has_value() || out[i].has_value()) {
            continue;
        }
        const bool                 is_left = homes[i].value().position.x < middle;
        const Dp_rectangle*        best    = nullptr;
        for (const bool wants_near : {true, false}) {
            for (const bool wants_side : {true, false}) { // its own side first
                for (const Dp_rectangle& slot : layout.command_slots) {
                    const bool is_match = (is_far(slot) != wants_near) && (((slot.position.x < middle) == is_left) == wants_side);
                    best = ((best == nullptr) && is_match && !is_taken(slot)) ? &slot : best;
                }
            }
        }
        out[i] = (best != nullptr) ? *best : homes[i].value();
    }
    return out;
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
    layout.end_turn    = make_rectangle(layout.menu_button.right() + narrow_margin, layout.menu_button.position.y, menu_button_size, menu_button_size);
    place_page(layout, screen_size, safe_area);
    if (is_upright(safe_area.size)) {
        place_upright_panel(layout, safe_area);
        if (top_edge.has_value()) {
            place_corner_buttons(layout, safe_area, top_edge.value());
        }
        const float panel_y = layout.panel.position.y;
        const float below   = std::max(safe_area.position.y, layout.menu_button.bottom());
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
    const float notices_y = std::max(layout.lists_window.bottom(), layout.menu_button.bottom());
    layout.map_notices = make_rectangle(0.0f, notices_y, panel_x, screen_size.y - notices_y);
    return layout;
}

} // namespace hextiles
