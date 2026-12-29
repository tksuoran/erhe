#include "game/unit_card.hpp"

#include "game/ui_style.hpp"
#include "tile_renderer.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace power_deluxe {

namespace {

constexpr float image_width  = 84.0f;
constexpr float image_height = 60.0f;
constexpr float text_x       = 92.0f;
constexpr float title_size   = 20.0f; // of the font, with the usual one of 16
constexpr float line_size    = 16.0f;
constexpr float place_size   = 14.0f;
constexpr float bar_height   = 8.0f;

// Of a text of this size, as the font grows
[[nodiscard]] auto get_line_height(const float font_size_dp) -> float
{
    return std::ceil(1.3f * ImGui::GetFontSize() * font_size_dp / line_size);
}

[[nodiscard]] auto make_place(const float x, const float y, const float width, const float height) -> Touch_place
{
    Touch_place place{Dp_rectangle{}};
    place.min = ImVec2{x, y};
    place.max = ImVec2{x + std::max(1.0f, width), y + height};
    return place;
}

void draw_bar(const Card_bar& bar, const Touch_place& line, const float font_size_dp, const fmt::format_string<const int&, const int&> numbers)
{
    const float  gap         = dp(8.0f);
    const float  width       = line.get_size().x;
    const float  height      = line.get_size().y;
    const float  label_width = std::max(0.24f * width, std::ceil(ImGui::CalcTextSize("Moves").x * font_size_dp / line_size) + dp(6.0f)); // the widest label
    const float  text_width  = 0.33f * width;
    const float  bar_width   = width - label_width - text_width - gap;
    if (bar_width < dp(16.0f)) { // no room for the bar: the numbers alone
        std::array<char, 32> value_text;
        *fmt::format_to_n(value_text.data(), value_text.size() - 1, numbers, bar.value, bar.max_value).out = '\0';
        fitted_text(make_place(line.min.x, line.min.y, label_width - dp(4.0f), height), font_size_dp, ImVec2{0.0f, 0.5f}, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], bar.label);
        fitted_text(make_place(line.min.x + label_width, line.min.y, width - label_width, height), font_size_dp, ImVec2{0.0f, 0.5f}, bar.is_low ? warning_color : ImGui::GetStyle().Colors[ImGuiCol_Text], value_text.data());
        return;
    }
    const float  share       = std::clamp(static_cast<float>(bar.value) / static_cast<float>(std::max(1, bar.max_value)), 0.0f, 1.0f);
    const float  y           = std::round(line.get_center().y - (0.5f * dp(bar_height)));
    const ImVec2 min         {line.min.x + label_width, y};
    const ImVec2 max         {min.x + bar_width, y + dp(bar_height)};
    const float  rounding    = 0.5f * dp(bar_height);

    fitted_text(make_place(line.min.x, line.min.y, label_width - dp(4.0f), height), font_size_dp, ImVec2{0.0f, 0.5f}, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], bar.label);
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    draw_list->AddRectFilled(min, max, IM_COL32_BLACK, rounding);
    if (share > 0.0f) {
        draw_list->PushClipRect(min, ImVec2{min.x + std::max(dp(2.0f), std::round(share * bar_width)), max.y}, true);
        draw_list->AddRectFilled(min, max, ImGui::GetColorU32(bar.color), rounding);
        draw_list->PopClipRect();
    }
    std::array<char, 32> text;
    *fmt::format_to_n(text.data(), text.size() - 1, numbers, bar.value, bar.max_value).out = '\0';
    fitted_text(make_place(max.x + gap, line.min.y, text_width, height), font_size_dp, ImVec2{0.0f, 0.5f}, bar.is_low ? warning_color : ImGui::GetStyle().Colors[ImGuiCol_Text], text.data());
}

}

void Unit_card::clear()
{
    has_image  = false;
    title[0]   = '\0';
    place[0]   = '\0';
    state[0]   = '\0';
    is_warning = false;
    bar_count  = 0;
    value_count = 0;
    is_own_city = false;
}

void Unit_card::add_value(const Card_value& value)
{
    values[value_count] = value;
    ++value_count;
}

void Unit_card::add_bar(const Card_bar& bar)
{
    bars[bar_count] = bar;
    ++bar_count;
}

auto get_health_text_color(const int value, const int max_value) -> ImVec4
{
    const float share = std::clamp(static_cast<float>(value) / static_cast<float>(std::max(1, max_value)), 0.0f, 1.0f);
    return ImVec4{0.37f + (0.63f * std::min(1.0f, 2.0f - (2.0f * share))), 0.30f + (0.58f * std::min(1.0f, 2.0f * share)), 0.35f, 1.0f};
}

namespace {

void draw_value(const Card_value& value, const Touch_place& cell, const float font_size_dp)
{
    const ImVec4* const  colors      = ImGui::GetStyle().Colors;
    const float          label_width = std::min(std::ceil(ImGui::CalcTextSize(value.label).x * font_size_dp / line_size) + 1.0f, 0.6f * cell.get_size().x);
    const float          value_x     = cell.min.x + label_width + dp(6.0f);
    std::array<char, 32> text;
    if (value.max_value.has_value()) {
        *fmt::format_to_n(text.data(), text.size() - 1, "{}/{}", value.value, value.max_value.value()).out = '\0';
    } else {
        *fmt::format_to_n(text.data(), text.size() - 1, "{}", value.value).out = '\0';
    }
    fitted_text(make_place(cell.min.x, cell.min.y, label_width, cell.get_size().y), font_size_dp, ImVec2{0.0f, 0.5f}, colors[ImGuiCol_TextDisabled], value.label);
    fitted_text(make_place(value_x, cell.min.y, cell.max.x - value_x, cell.get_size().y), font_size_dp, ImVec2{0.0f, 0.5f}, colors[ImGuiCol_Text], text.data());
}

void compact_card_imgui(Tile_renderer& tile_renderer, const Unit_card& card, const float room_dp)
{
    constexpr float compact_image_width  = 56.0f;
    constexpr float compact_image_height = 40.0f;
    constexpr float compact_title_size   = 18.0f;
    constexpr float compact_line_size    = 15.0f;
    constexpr float column_gap           = 12.0f;

    const ImVec4* const colors = ImGui::GetStyle().Colors;
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const float  width  = ImGui::GetContentRegionAvail().x - dp(room_dp);
    const float  left   = corner.x + (card.has_image ? dp(compact_image_width + 8.0f) : 0.0f);
    const float  right  = corner.x + width;
    const float  gap    = dp(column_gap);

    // The state has the third line, or the place beside the name when bars need that line
    const bool        has_state     = card.state[0] != '\0';
    const std::size_t cell_limit    = card.is_own_city ? 2 : 4;
    const bool        is_state_line = has_state && !card.is_own_city && (card.bar_count <= 2);
    const bool        is_state_top  = has_state && !is_state_line;
    const char* const beside        = is_state_top ? card.state.data() : card.place.data();
    const ImVec4&     state_color   = card.is_warning ? warning_color : waiting_color;

    // The name has the room that it needs, up to six tenths of the line
    const float title_height = get_line_height(compact_title_size);
    const float title_width  = std::min(std::ceil(ImGui::CalcTextSize(card.title.data()).x * compact_title_size / line_size) + 1.0f, (beside[0] != '\0') ? (0.6f * (right - left)) : (right - left));
    fitted_text(make_place(left, corner.y, title_width, title_height), compact_title_size, ImVec2{0.0f, 0.5f}, colors[ImGuiCol_Text], card.title.data());
    if (beside[0] != '\0') {
        const float place_x = left + title_width + gap;
        fitted_text(make_place(place_x, corner.y, right - place_x, title_height), place_size, ImVec2{1.0f, 0.5f}, is_state_top ? state_color : colors[ImGuiCol_TextDisabled], beside);
    }
    float             y            = corner.y + title_height;
    const float       cell_height  = get_line_height(compact_line_size);
    const float       column_width = 0.5f * (right - left - gap);
    const std::size_t cell_count   = std::min(is_state_line ? std::size_t{2} : cell_limit, card.bar_count + card.value_count);
    for (std::size_t i = 0; i < cell_count; ++i) {
        const Touch_place cell = make_place(left + (((i % 2) == 1) ? (column_width + gap) : 0.0f), y, column_width, cell_height);
        if (i < card.bar_count) {
            draw_bar(card.bars[i], cell, compact_line_size, "{}/{}");
        } else {
            draw_value(card.values[i - card.bar_count], cell, compact_line_size);
        }
        if (((i % 2) == 1) || (i + 1 == cell_count)) {
            y += cell_height;
        }
    }
    if (is_state_line) {
        fitted_text(make_place(left, y, right - left, cell_height), place_size, ImVec2{0.0f, 0.5f}, state_color, card.state.data());
        y += cell_height;
    }
    if (card.has_image) {
        y = std::max(y, corner.y + dp(compact_image_height));
        tile_renderer.draw_unit_tile(card.image, glm::vec2{corner.x + (0.5f * dp(compact_image_width)), 0.5f * (corner.y + y)}, dp(compact_image_height));
    }
    ImGui::SetCursorScreenPos(corner);
    ImGui::Dummy(ImVec2{width, y - corner.y});
}

}

void unit_card_imgui(Tile_renderer& tile_renderer, const Unit_card& card, const Info_density density, const float room_dp)
{
    if (density == Info_density::compact) {
        compact_card_imgui(tile_renderer, card, room_dp);
        return;
    }
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const float  width  = ImGui::GetContentRegionAvail().x - dp(room_dp);
    const float  left   = card.has_image ? dp(text_x) : 0.0f;
    float        y      = corner.y;
    const auto next_line = [&](const float height) -> Touch_place {
        const Touch_place line = make_place(corner.x + left, y, width - left, height);
        y += height;
        return line;
    };
    const ImVec4* const colors = ImGui::GetStyle().Colors;
    fitted_text(next_line(get_line_height(title_size)), title_size, ImVec2{0.0f, 0.5f}, colors[ImGuiCol_Text], card.title.data());
    for (std::size_t i = 0; i < card.bar_count; ++i) {
        draw_bar(card.bars[i], next_line(get_line_height(line_size)), line_size, "{} of {}");
    }
    if (card.has_image) {
        const float middle = corner.y + (0.5f * std::max(dp(image_height), y - corner.y));
        tile_renderer.draw_unit_tile(card.image, glm::vec2{corner.x + (0.5f * dp(image_width)), middle}, dp(image_height));
        y = std::max(y, corner.y + dp(image_height));
    }
    if (card.place[0] != '\0') {
        fitted_text(next_line(get_line_height(place_size)), place_size, ImVec2{0.0f, 0.5f}, colors[ImGuiCol_TextDisabled], card.place.data());
    }
    if (card.state[0] != '\0') {
        fitted_text(next_line(get_line_height(place_size)), place_size, ImVec2{0.0f, 0.5f}, card.is_warning ? warning_color : waiting_color, card.state.data());
    }
    ImGui::SetCursorScreenPos(corner);
    ImGui::Dummy(ImVec2{width, y - corner.y});
}

auto unit_row_imgui(
    Tile_renderer&    tile_renderer,
    const unit_tile_t image,
    const char* const name,
    const char* const detail,
    const float       indent_dp
) -> bool
{
    constexpr float row_height       = 52.0f;
    constexpr float row_image_width  = 48.0f;
    constexpr float row_image_height = 34.0f;

    const ImVec4* const colors  = ImGui::GetStyle().Colors;
    const ImVec2        corner  {ImGui::GetCursorScreenPos().x + dp(indent_dp), ImGui::GetCursorScreenPos().y};
    const float         height  = std::max(dp(row_height), get_line_height(line_size) + get_line_height(place_size) + dp(6.0f));
    const Touch_place   row     = make_place(corner.x, corner.y, ImGui::GetContentRegionAvail().x - dp(indent_dp), height);
    ImGui::SetCursorScreenPos(corner);
    const bool        is_pressed = ImGui::InvisibleButton(name, row.get_size());
    const bool        is_lit     = ImGui::IsItemActive();
    ImDrawList* const draw_list  = ImGui::GetWindowDrawList();
    draw_list->AddRectFilled(row.min, row.max, ImGui::GetColorU32(colors[is_lit ? ImGuiCol_ButtonActive : ImGuiCol_FrameBg]), ImGui::GetStyle().FrameRounding);
    draw_list->AddRect      (row.min, row.max, ImGui::GetColorU32(colors[ImGuiCol_Border]), ImGui::GetStyle().FrameRounding, dp(1.0f));

    const float left        = row.min.x + dp(row_image_width + 16.0f);
    const float text_width  = row.max.x - left - dp(8.0f);
    const float name_height = get_line_height(line_size);
    const float top         = std::round(row.get_center().y - (0.5f * (name_height + get_line_height(place_size))));
    fitted_text(make_place(left, top,               text_width, name_height),                 line_size,  ImVec2{0.0f, 0.5f}, colors[ImGuiCol_Text], name);
    fitted_text(make_place(left, top + name_height, text_width, get_line_height(place_size)), place_size, ImVec2{0.0f, 0.5f}, colors[is_lit ? ImGuiCol_Text : ImGuiCol_TextDisabled], detail);
    tile_renderer.draw_unit_tile(image, glm::vec2{row.min.x + dp(8.0f + (0.5f * row_image_width)), row.get_center().y}, dp(row_image_height));
    ImGui::SetCursorScreenPos(corner); // the image has moved it
    ImGui::Dummy(row.get_size());
    return is_pressed;
}

} // namespace power_deluxe
