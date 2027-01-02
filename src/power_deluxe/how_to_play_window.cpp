#include "how_to_play_window.hpp"

#include "game/direction_button.hpp"
#include "key_group.hpp"
#include "page_parts.hpp"
#include "terrain_type.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_renderer.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace power_deluxe {

namespace {

class Meaning
{
public:
    const char* name;
    const char* text;
};

constexpr std::array<Meaning, 5> c_gestures{{
    {"Tap",        "Selects the hex. Tap it again for the next unit there."},
    {"Double tap", "Zooms in one step, and from close up back out."},
    {"Drag",       "On the map it scrolls. On the buttons of a unit it moves the unit; drag back to cancel."},
    {"Pinch",      "Move or zoom the map with two fingers."},
    {"Long press", "Tells about the hex: terrain, units, odds."}
}};

constexpr std::array<Meaning, 3> c_second_taps{{
    {"Attack",  "The arrow shows the chance to win. Tap it, then tap Attack."},
    {"Target",  "Go To, Fire At, Demolish and Unload wait for a hex. Tap it to see what happens, and again to do it. Cancel drops the order."},
    {"Disband", "Asks first."}
}};

class Direction_sample
{
public:
    Direction_drawing drawing;
    const char*       text;
    bool              has_enemy{false};
};

constexpr std::array<Direction_sample, 7> c_directions{{
    {{.use = Direction_use::move},                                   "Yellow: moves the unit one hex."},
    {{.use = Direction_use::attack, .win = 0.65},                    "Red with swords: attacks; the number is the chance to win.", true},
    {{.use = Direction_use::blocked},                                "Dark red: an enemy that the unit can not attack now.", true},
    {{.use = Direction_use::blocked},                                "Grey: not possible. Tap it to be told why."},
    {{.use = Direction_use::move, .risk = Step_risk::fuel},          "Purple outline, Fuel?: after this move the fuel does not bring the unit back."},
    {{.use = Direction_use::move, .risk = Step_risk::terrain_damage}, "Orange red outline, Risk: the terrain can take hit points."},
    {{.use = Direction_use::load},                                   "Load or Unload: into or out of a carrier."}
}};

class Color_sample
{
public:
    Key_group   group;
    const char* text;
};

constexpr std::array<Color_sample, 4> c_colors{{
    {Key_group::move,      "Move"},
    {Key_group::choose,    "Prev, Skip, Next"},
    {Key_group::orders,    "Unit orders"},
    {Key_group::engineers, "Engineers"}
}};

// Names at the left, as wide as the widest one, and what they mean, wrapped
void meanings_imgui(const char* const name, const std::span<const Meaning> meanings)
{
    float name_width = 0.0f;
    for (const Meaning& meaning : meanings) {
        name_width = std::max(name_width, ImGui::CalcTextSize(meaning.name).x);
    }
    if (!ImGui::BeginTable(name, 2, ImGuiTableFlags_NoSavedSettings)) {
        return;
    }
    ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, name_width + dp(8.0f));
    ImGui::TableSetupColumn("text", ImGuiTableColumnFlags_WidthStretch);
    for (const Meaning& meaning : meanings) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(meaning.name);
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", meaning.text);
    }
    ImGui::EndTable();
}

// The buttons are pictures here: they are drawn as the panel draws them, and are no items
void directions_imgui(Tile_renderer& tile_renderer, const terrain_tile_t terrain_tile, const Hex_units& enemy, ImFont* const icon_font)
{
    const float height = std::max(dp(52.0f), 2.5f * ImGui::GetFontSize());
    const float width  = std::ceil(height * 2.0f / std::sqrt(3.0f));
    const float inset  = dp(2.0f); // the border of the left point stays inside
    for (const Direction_sample& sample : c_directions) {
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        const ImVec2 start{cursor.x + inset, cursor.y};
        Touch_place  place{Dp_rectangle{}};
        place.min = start;
        place.max = ImVec2{start.x + width, start.y + height};
        Direction_drawing drawing = sample.drawing;
        drawing.terrain_tile = terrain_tile;
        if (sample.has_enemy) {
            drawing.units     = enemy;
            drawing.has_enemy = true;
        }
        draw_direction_button(tile_renderer, place, direction_first, drawing, icon_font);
        const float text_x      = width + dp(12.0f);
        const float text_width  = std::max(1.0f, ImGui::GetContentRegionAvail().x - text_x);
        const float text_height = ImGui::CalcTextSize(sample.text, nullptr, false, text_width).y;
        ImGui::SetCursorScreenPos(ImVec2{start.x + text_x, start.y + std::max(0.0f, 0.5f * (height - text_height))});
        ImGui::TextWrapped("%s", sample.text);
        ImGui::SetCursorScreenPos(cursor);
        ImGui::Dummy(ImVec2{width, std::max(height, text_height)});
    }
}

void color_hexagon(const Touch_place& place, const Button_colors& colors, const char* const text)
{
    draw_hexagon(place, colors.fill, colors.border, 1.5f);
    fitted_text(get_hexagon_text_place(place), 14.0f, ImVec2{0.5f, 0.5f}, colors.text, text);
}

// Two rows of three wide hexagons
void colors_imgui()
{
    const float  gap    = dp(8.0f);
    const float  inset  = dp(2.0f);
    const float  width  = std::floor((ImGui::GetContentRegionAvail().x - (2.0f * gap) - (2.0f * inset)) / 3.0f);
    const float  height = std::max(dp(40.0f), 2.0f * ImGui::GetFontSize());
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const ImVec2 start{cursor.x + inset, cursor.y};
    const auto place_of = [start, gap, width, height](const std::size_t index) -> Touch_place {
        Touch_place place{Dp_rectangle{}};
        place.min = ImVec2{start.x + (static_cast<float>(index % 3) * (width + gap)), start.y + (static_cast<float>(index / 3) * (height + gap))};
        place.max = ImVec2{place.min.x + width, place.min.y + height};
        return place;
    };
    for (std::size_t i = 0; i < c_colors.size(); ++i) {
        color_hexagon(place_of(i), get_group_colors(c_colors[i].group, Button_look::normal), c_colors[i].text);
    }
    color_hexagon(place_of(c_colors.size()),     get_button_colors(Button_look::go),       "End Turn");
    color_hexagon(place_of(c_colors.size() + 1), get_button_colors(Button_look::disabled), "Not possible");
    ImGui::Dummy(ImVec2{(3.0f * width) + (2.0f * gap), (2.0f * height) + gap});
}

}

How_to_play_window::How_to_play_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Tile_renderer&               tile_renderer,
    const Tiles&                 tiles
)
    : Page_window    {imgui_renderer, imgui_windows, "How to Play", "how_to_play"}
    , m_tile_renderer{tile_renderer}
    , m_tiles        {tiles}
{
    hide_window();
}

auto How_to_play_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.wide_page_body;
}

void How_to_play_window::content_imgui()
{
    if (!is_page()) {
        return;
    }
    const Page_columns columns = get_page_columns(get_page_layout().wide_page_body, 0.0f);
    if (begin_region("##left", columns.left)) {
        ImGui::SeparatorText("Fingers"); // headings that a large font does not cut off
        meanings_imgui("gestures", c_gestures);
        ImGui::SeparatorText("Second Taps");
        meanings_imgui("second_taps", c_second_taps);
    }
    end_region();
    if (begin_region(columns.right_name, columns.right)) {
        ImGui::SeparatorText("Directions");
        const Hex_units enemy{.unit_tile = m_tile_renderer.get_single_unit_tile(1, m_tiles.get_start_unit_type()), .player = 1};
        directions_imgui(m_tile_renderer, m_tiles.get_terrain_tile_from_terrain(Terrain_default), enemy, m_imgui_renderer.material_design_font());
        ImGui::SeparatorText("Colors");
        colors_imgui();
    }
    end_region();
}

} // namespace power_deluxe
