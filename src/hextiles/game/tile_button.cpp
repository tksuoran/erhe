#include "game/tile_button.hpp"

#include "tile_renderer.hpp"
#include "ui_scale.hpp"

#include <array>

namespace hextiles {

namespace {

class Tile_dimming
{
public:
    float brightness; // of the tile
    float opacity;    // the rest is the fill
};

[[nodiscard]] auto get_dimming(const Tile_look look) -> Tile_dimming
{
    switch (look) {
        case Tile_look::blocked: return {0.45f, 0.45f};
        case Tile_look::blocked_enemy: return {0.45f, 0.25f};
        case Tile_look::attack:  return {0.55f, 0.45f};
        case Tile_look::tinted:  return {0.45f, 0.50f};
        case Tile_look::filled:  return {0.80f, 0.20f};
        default:                 return {0.62f, 1.00f};
    }
}

[[nodiscard]] auto is_dark(const ImVec4& color) -> bool
{
    return (color.x + color.y + color.z) < 0.9f;
}

[[nodiscard]] auto get_edge_color(const ImVec4& color) -> ImVec4
{
    return is_dark(color) ? ImVec4{1.0f, 1.0f, 1.0f, 0.0f} : ImVec4{0.020f, 0.027f, 0.039f, 0.85f}; // a dark text stands on a bright fill
}

}

void draw_tile_hexagon(Tile_renderer& tile_renderer, const Touch_place& place, const std::optional<terrain_tile_t>& terrain_tile, const Tile_look look, const Button_colors& colors, const float border_dp, const std::optional<unit_tile_t>& city_tile)
{
    if (!terrain_tile.has_value()) {
        draw_hexagon(place, colors.fill, colors.border, border_dp);
        return;
    }
    constexpr ImVec4            none   {0.0f, 0.0f, 0.0f, 0.0f};
    const std::array<ImVec2, 6> corners = get_hexagon_corners(place);
    const ImVec2                center  = place.get_center();
    const Tile_dimming          dimming = get_dimming(look);
    draw_hexagon(place, colors.fill, none, border_dp);
    tile_renderer.draw_terrain(
        terrain_tile.value(), corners, glm::vec2{center.x, center.y}, place.get_size().y,
        glm::vec4{dimming.brightness, dimming.brightness, dimming.brightness, dimming.opacity}
    );
    if (city_tile.has_value()) {
        const float opacity = ((look == Tile_look::blocked) || (look == Tile_look::blocked_enemy)) ? 0.5f : 0.7f;
        tile_renderer.draw_city(city_tile.value(), corners, glm::vec2{center.x, center.y}, place.get_size().y, glm::vec4{1.0f, 1.0f, 1.0f, opacity});
    }
    draw_hexagon(place, none, colors.border, border_dp);
}

void tile_text(const Touch_place& place, const float font_size_dp, const ImVec4& color, const char* const text)
{
    const ImVec4 edge   = get_edge_color(color);
    const float  offset = dp(1.0f);
    if (edge.w > 0.0f) {
        for (const ImVec2 direction : {ImVec2{-1.0f, -1.0f}, ImVec2{1.0f, -1.0f}, ImVec2{-1.0f, 1.0f}, ImVec2{1.0f, 1.0f}}) {
            Touch_place shadow = place;
            shadow.min = ImVec2{place.min.x + (offset * direction.x), place.min.y + (offset * direction.y)};
            shadow.max = ImVec2{place.max.x + (offset * direction.x), place.max.y + (offset * direction.y)};
            fitted_text(shadow, font_size_dp, ImVec2{0.5f, 0.5f}, edge, text);
        }
    }
    fitted_text(place, font_size_dp, ImVec2{0.5f, 0.5f}, color, text);
}

void tile_arrow(const ImVec2 center, const float length, const float turn_degrees, const ImVec4& color)
{
    const ImVec4 edge = get_edge_color(color);
    if (edge.w > 0.0f) {
        draw_arrow(center, 1.35f * length, turn_degrees, edge);
    }
    draw_arrow(center, length, turn_degrees, color);
}

} // namespace hextiles
