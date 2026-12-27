#include "game/direction_button.hpp"

#include "game/tile_button.hpp"
#include "key_group.hpp"
#include "tile_renderer.hpp"
#include "touch_icons.hpp"
#include "ui_scale.hpp"

#include <fmt/format.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>

namespace hextiles {

namespace {

constexpr ImVec4        patch_color   {0.020f, 0.027f, 0.039f, 0.80f}; // behind an arrow or a text on a city
constexpr Button_colors enemy_colors  {{0.290f, 0.063f, 0.059f, 1.0f}, {0.600f, 0.255f, 0.235f, 1.0f}, {0.540f, 0.520f, 0.560f, 1.0f}, {0.540f, 0.520f, 0.560f, 1.0f}}; // that can not be attacked now
constexpr Button_colors damage_colors {{0.950f, 0.300f, 0.030f, 1.0f}, {1.000f, 0.510f, 0.240f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}};
constexpr Button_colors fuel_colors   {{0.560f, 0.170f, 0.900f, 1.0f}, {0.800f, 0.560f, 1.000f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}};
constexpr Button_colors waiting_colors{{1.000f, 0.290f, 0.251f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}};

// Where things stand, in heights of the button from its middle; mirrored for the western directions
class Button_plan
{
public:
    glm::vec2 arrow;
    glm::vec2 swords; // beside the arrow
    glm::vec2 text;
    float     text_half_width;
    glm::vec2 units;      // over the text
    glm::vec2 only_units; // without a text
};

constexpr float units_height      = 0.46f;
constexpr float only_units_height = 0.62f;

[[nodiscard]] auto get_plan(const direction_t direction) -> Button_plan
{
    constexpr Button_plan north     {{ 0.00f,  0.38f}, { 0.20f,  0.32f}, {0.00f, 0.09f}, 0.42f, {0.00f, -0.24f}, {0.00f, -0.11f}};
    constexpr Button_plan north_east{{-0.33f,  0.19f}, {-0.32f, -0.06f}, {0.10f, 0.23f}, 0.29f, {0.11f, -0.13f}, {0.10f, -0.04f}};
    constexpr Button_plan south_east{{-0.33f, -0.19f}, {-0.32f,  0.06f}, {0.10f, 0.26f}, 0.29f, {0.11f, -0.10f}, {0.10f,  0.04f}};
    constexpr Button_plan south     {{ 0.00f, -0.38f}, { 0.20f, -0.32f}, {0.00f, 0.32f}, 0.34f, {0.00f, -0.02f}, {0.00f,  0.11f}};
    const auto mirror = [](Button_plan plan) -> Button_plan {
        for (glm::vec2* const position : {&plan.arrow, &plan.swords, &plan.text, &plan.units, &plan.only_units}) {
            position->x = -position->x;
        }
        return plan;
    };
    switch (direction) {
        case direction_north:      return north;
        case direction_north_east: return north_east;
        case direction_south_east: return south_east;
        case direction_south:      return south;
        case direction_south_west: return mirror(south_east);
        default:                   return mirror(north_east);
    }
}

}

auto get_look(const Direction_drawing& drawing) -> Direction_look
{
    return
        (drawing.use == Direction_use::attack)      ? Direction_look::red        :
        drawing.has_enemy                           ? Direction_look::dark_red   :
        (drawing.use == Direction_use::blocked)     ? Direction_look::grey       :
        (drawing.risk == Step_risk::fuel)           ? Direction_look::purple     :
        (drawing.risk == Step_risk::terrain_damage) ? Direction_look::orange_red : Direction_look::yellow;
}

auto c_str(const Direction_look look) -> const char*
{
    switch (look) {
        case Direction_look::grey:       return "grey";
        case Direction_look::yellow:     return "yellow";
        case Direction_look::orange_red: return "orange_red";
        case Direction_look::purple:     return "purple";
        case Direction_look::red:        return "red";
        case Direction_look::dark_red:   return "dark_red";
        default:                         return "?";
    }
}

void draw_direction_button(Tile_renderer& tile_renderer, const Touch_place& place, const direction_t direction, const Direction_drawing& drawing, ImFont* const icon_font)
{
    const Direction_use  use         = drawing.use;
    const Direction_look look        = get_look(drawing);
    const bool           is_waiting  = drawing.emphasis == Direction_emphasis::waiting;
    const bool           is_held     = drawing.emphasis == Direction_emphasis::held;
    const bool           is_possible = use != Direction_use::blocked;
    const bool           is_risky    = (look == Direction_look::orange_red) || (look == Direction_look::purple);
    const Button_colors  colors      =
        (look == Direction_look::red)        ? ((is_waiting || is_held) ? waiting_colors : attack_colors) :
        (look == Direction_look::dark_red)   ? enemy_colors  :
        (look == Direction_look::orange_red) ? damage_colors :
        (look == Direction_look::purple)     ? fuel_colors   :
        get_group_colors(Key_group::move, !is_possible ? Button_look::disabled : (is_held ? Button_look::selected : Button_look::normal));
    const Tile_look      tile_look   =
        (is_possible && (is_waiting || is_held)) ? Tile_look::filled  :
        (look == Direction_look::dark_red)       ? Tile_look::blocked_enemy :
        !is_possible                             ? Tile_look::blocked :
        (look == Direction_look::red)            ? Tile_look::attack  :
        is_risky                                 ? Tile_look::tinted  : Tile_look::possible;
    const bool                       has_city  = drawing.units.has_value() && drawing.units.value().is_city;
    const bool                       has_units = drawing.units.has_value() && !has_city;
    const std::optional<unit_tile_t> city_tile = has_city ? std::optional<unit_tile_t>{drawing.units.value().unit_tile} : std::nullopt;
    draw_tile_hexagon(tile_renderer, place, drawing.terrain_tile, tile_look, colors, is_possible ? 2.5f : ((look == Direction_look::dark_red) ? 1.5f : 1.0f), city_tile);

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
    const float  height      = place.get_size().y;
    const ImVec2 center      = place.get_center();
    const auto   at          = [&](const glm::vec2 position) -> ImVec2 { return ImVec2{center.x + (height * position.x), center.y + (height * position.y)}; };
    const bool   has_caption = caption[0] != '\0';
    const float  degrees     = 60.0f * static_cast<float>(direction);
    Button_plan  plan        = get_plan(direction);
    const float  arrow_size  = (has_units || has_caption) ? 0.20f : (is_possible ? 0.30f : 0.25f);
    if (!has_units && !has_caption) { // the arrow has the button for itself
        plan.arrow *= 0.85f;
    }
    if (!has_units && (use != Direction_use::attack)) {
        plan.text.y -= 0.12f;
    }
    if (has_units) {
        const float  size    = has_caption ? units_height : only_units_height;
        const float  opacity = ((drawing.units.value().opacity == Unit_opacity::half) ? 0.5f : 1.0f) * (is_possible ? 1.0f : 0.85f);
        const ImVec2 middle  = at(has_caption ? plan.units : plan.only_units);
        tile_renderer.draw_unit_tile(drawing.units.value().unit_tile, glm::vec2{middle.x, middle.y}, size * height, opacity);
    }
    if (has_city) { // whose pattern is over all of the button
        ImGui::GetWindowDrawList()->AddCircleFilled(at(plan.arrow), 0.16f * height, ImGui::GetColorU32(patch_color));
    }
    tile_arrow(at(plan.arrow), arrow_size * height, degrees, colors.symbol);
    if ((use == Direction_use::attack) && (icon_font != nullptr)) { // for who does not tell red from yellow
        draw_icon(icon_font, at(plan.swords), 0.23f * height, colors.symbol, touch_icons::c_sword_cross);
    }
    if (has_caption) {
        const float text_height = has_units ? 0.23f : 0.28f;
        Touch_place text{Dp_rectangle{}};
        text.min = at(plan.text - glm::vec2{plan.text_half_width, 0.5f * text_height});
        text.max = at(plan.text + glm::vec2{plan.text_half_width, 0.5f * text_height});
        if (has_city) {
            const float half_width = 0.5f * std::min(ImGui::CalcTextSize(caption).x + (0.12f * height), text.get_size().x);
            const float middle     = text.get_center().x;
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{middle - half_width, text.min.y}, ImVec2{middle + half_width, text.max.y}, ImGui::GetColorU32(patch_color), 0.08f * height);
        }
        tile_text(text, 15.0f, colors.text, caption);
    }
}

} // namespace hextiles
