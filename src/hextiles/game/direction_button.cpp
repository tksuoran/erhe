#include "game/direction_button.hpp"

#include "key_group.hpp"
#include "touch_icons.hpp"
#include "ui_scale.hpp"

#include <fmt/format.h>

#include <array>

namespace hextiles {

namespace {

constexpr Button_colors waiting_colors{{1.000f, 0.290f, 0.251f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}};

}

void draw_direction_button(const Touch_place& place, const direction_t direction, const Direction_drawing& drawing, ImFont* const icon_font)
{
    const Direction_use use        = drawing.use;
    const bool          is_waiting = drawing.emphasis == Direction_emphasis::waiting;
    const bool          is_held    = drawing.emphasis == Direction_emphasis::held;
    const Button_look   look       = (use == Direction_use::blocked) ? Button_look::disabled : (is_held ? Button_look::selected : Button_look::normal);
    const Button_colors colors     = (use == Direction_use::attack) ? ((is_waiting || is_held) ? waiting_colors : attack_colors) : get_group_colors(Key_group::move, look);
    draw_hexagon(place, colors.fill, colors.border, (use == Direction_use::blocked) ? 1.0f : 2.0f);

    // What the color says is said by a word or a number too
    std::array<char, 16> chance;
    const char*          caption = "";
    if (is_waiting) {
        caption = "Attack";
    } else if (use == Direction_use::attack) {
        *fmt::format_to_n(chance.data(), chance.size() - 1, "{:.0f} %", 100.0 * drawing.win).out = '\0';
        caption = chance.data();
    } else if (use == Direction_use::load) {
        caption = "Load";
    } else if (use == Direction_use::unload) {
        caption = "Unload";
    } else if (use == Direction_use::move) {
        caption = (drawing.risk == Step_risk::fuel) ? "Fuel?" : ((drawing.risk == Step_risk::terrain_damage) ? "Risk" : "");
    }
    const float  degrees = 60.0f * static_cast<float>(direction);
    const ImVec2 size    = place.get_size();
    const ImVec2 center  = place.get_center();
    if (caption[0] == '\0') {
        draw_arrow(center, ((use == Direction_use::blocked) ? 0.28f : 0.42f) * size.y, degrees, colors.symbol);
        return;
    }
    const float symbol_y    = center.y - (0.18f * size.y);
    const float symbol_size = 0.30f * size.y;
    if ((use == Direction_use::attack) && (icon_font != nullptr)) { // crossed swords, for who does not tell red from yellow
        draw_arrow(ImVec2{center.x - (0.6f * symbol_size), symbol_y}, symbol_size, degrees, colors.symbol);
        draw_icon(icon_font, ImVec2{center.x + (0.7f * symbol_size), symbol_y}, 1.1f * symbol_size, colors.symbol, touch_icons::c_sword_cross);
    } else {
        draw_arrow(ImVec2{center.x, symbol_y}, symbol_size, degrees, colors.symbol);
    }
    fitted_text(get_hexagon_line_place(place, 0.70f, 0.30f), 15.0f, ImVec2{0.5f, 0.5f}, colors.text, caption);
}

} // namespace hextiles
