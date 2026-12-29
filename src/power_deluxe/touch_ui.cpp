#include "touch_ui.hpp"

#include "android_activity.hpp"
#include "key_group.hpp"
#include "page_window.hpp"
#include "ui_scale.hpp"

#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace power_deluxe {

namespace {

constexpr float usual_font_size = 16.0f;

[[nodiscard]] auto to_imvec2(const glm::vec2 value) -> ImVec2
{
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto mix(const ImVec4& a, const ImVec4& b, const float share) -> ImVec4
{
    return ImVec4{a.x + (share * (b.x - a.x)), a.y + (share * (b.y - a.y)), a.z + (share * (b.z - a.z)), 1.0f};
}

[[nodiscard]] auto to_vec2(const ImVec2 value) -> glm::vec2
{
    return glm::vec2{value.x, value.y};
}

constexpr ImVec4 disabled_fill  {0.118f, 0.145f, 0.184f, 1.0f};
constexpr ImVec4 disabled_border{0.227f, 0.271f, 0.333f, 1.0f};
constexpr ImVec4 disabled_text  {0.455f, 0.514f, 0.596f, 1.0f};
constexpr ImVec4 dark_text      {0.030f, 0.024f, 0.012f, 1.0f};
constexpr ImVec4 go_fill        {0.000f, 0.420f, 0.500f, 1.0f};
constexpr ImVec4 go_border      {0.300f, 0.880f, 0.960f, 1.0f};
constexpr ImVec4 go_text        {0.900f, 1.000f, 1.000f, 1.0f};

ImFont* strong_text_font{nullptr};

[[nodiscard]] auto is_strong(const ImVec4& color) -> bool
{
    const bool is_dark = (color.x + color.y + color.z) < 0.9f;
    const bool is_go   = (color.x == go_text.x) && (color.y == go_text.y) && (color.z == go_text.z);
    return is_dark || is_go;
}

}

void set_strong_text_font(ImFont* const font)
{
    strong_text_font = font;
}

auto get_button_colors(const Button_look look) -> Button_colors
{
    constexpr ImVec4    none  {0.0f, 0.0f, 0.0f, 0.0f};
    const ImVec4* const colors{ImGui::GetStyle().Colors};
    const ImVec4&       text  {colors[ImGuiCol_Text]};
    switch (look) {
        case Button_look::disabled: return Button_colors{disabled_fill, disabled_border, disabled_text, disabled_text};
        case Button_look::selected: return Button_colors{colors[ImGuiCol_ButtonActive], ImVec4{0.56f, 0.76f, 1.00f, 1.0f}, text, text};
        case Button_look::go:       return Button_colors{go_fill, go_border, go_text, go_text};
        case Button_look::flat:     return Button_colors{none, none, text, text};
        default:                    return Button_colors{colors[ImGuiCol_Button], colors[ImGuiCol_Border], text, text};
    }
}

auto get_group_colors(const Key_group group, const Button_look look) -> Button_colors
{
    const Group_style& style = get_style(group);
    const ImVec4       color = ImGui::ColorConvertU32ToFloat4(style.color);
    switch (look) {
        case Button_look::disabled: return Button_colors{disabled_fill, mix(disabled_fill, color, 0.35f), disabled_text, disabled_text};
        case Button_look::selected: return Button_colors{color, color, dark_text, dark_text};
        default:                    return Button_colors{ImGui::ColorConvertU32ToFloat4(style.fill), color, color, ImGui::GetStyle().Colors[ImGuiCol_Text]};
    }
}

void Touch_ui::update_layout(const glm::vec2 window_size, const glm::vec2 safe_position, const glm::vec2 safe_size, const float pixels_per_dp, const std::optional<Top_edge>& top_edge)
{
    std::optional<Top_edge> edge = top_edge;
    if (edge.has_value()) {
        for (float* const length : {&edge.value().cutout_left, &edge.value().cutout_right, &edge.value().corner_radius}) {
            *length /= pixels_per_dp;
        }
    }
    m_layout = get_touch_layout(
        window_size / pixels_per_dp,
        Dp_rectangle{.position = safe_position / pixels_per_dp, .size = safe_size / pixels_per_dp},
        edge
    );
}

auto Touch_ui::get_layout() const -> const Touch_layout&
{
    return m_layout;
}

void Touch_ui::add_page(Page_window& page)
{
    page.become_page(*this);
    if (page.is_window_visible()) {
        open_page(page);
    }
}

void Touch_ui::open_page(Page_window& page)
{
    close_page(page);
    if (m_page_handler) {
        m_page_handler();
    }
    m_pages.push_back(&page);
}

void Touch_ui::close_page(Page_window& page)
{
    std::erase(m_pages, &page);
}

void Touch_ui::set_page_handler(std::function<void()> handler)
{
    m_page_handler = std::move(handler);
}

auto Touch_ui::get_page() const -> Page_window*
{
    return m_pages.empty() ? nullptr : m_pages.back();
}

void Touch_ui::answer_press()
{
    const ImGuiContext& context    = *ImGui::GetCurrentContext();
    const bool          is_pressed = (m_held_item != 0) && (context.ActiveId == 0) && (context.HoveredId == m_held_item) && context.IO.MouseReleased[ImGuiMouseButton_Left];
    const bool          is_window  = (context.ActiveIdWindow != nullptr) && (context.ActiveId == context.ActiveIdWindow->MoveId);
    m_held_item = is_window ? 0 : context.ActiveId;
    if (is_pressed) {
        vibrate();
    }
}

void Touch_ui::vibrate()
{
    ++m_press_count;
    if (m_press_vibration > 0) {
        vibrate_for_press(m_press_vibration);
    }
}

void Touch_ui::set_press_vibration(const int strength_percent)
{
    m_press_vibration = strength_percent;
}

auto Touch_ui::get_press_vibration() const -> int
{
    return m_press_vibration;
}

auto Touch_ui::get_press_count() const -> int
{
    return m_press_count;
}

Touch_place::Touch_place(const Dp_rectangle& rectangle)
    : min{dp(rectangle.position.x), dp(rectangle.position.y)}
    , max{dp(rectangle.right()),    dp(rectangle.bottom())}
{
}

auto Touch_place::get_size() const -> ImVec2
{
    return ImVec2{max.x - min.x, max.y - min.y};
}

auto Touch_place::get_center() const -> ImVec2
{
    return ImVec2{0.5f * (min.x + max.x), 0.5f * (min.y + max.y)};
}

auto get_touch_window_flags() -> ImGuiWindowFlags
{
    return
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoBringToFrontOnFocus;
}

void place_next_window(const Dp_rectangle& rectangle)
{
    const Touch_place place{rectangle};
    ImGui::SetNextWindowPos (place.min);
    ImGui::SetNextWindowSize(place.get_size());
}

void fitted_text(const Touch_place& place, const float font_size_dp, const ImVec2 align, const ImVec4& color, const char* const text)
{
    ImFont* const font        = (is_strong(color) && (strong_text_font != nullptr)) ? strong_text_font : ImGui::GetFont();
    const float   wanted_size = ImGui::GetFontSize() * font_size_dp / usual_font_size;
    const ImVec2  wanted      = font->CalcTextSizeA(wanted_size, FLT_MAX, 0.0f, text);
    const ImVec2  room        = place.get_size();
    const float   scale       = std::min({1.0f, room.x / std::max(1.0f, wanted.x), room.y / std::max(1.0f, wanted.y)});
    const float   font_size   = std::max(1.0f, std::floor(scale * wanted_size));
    const ImVec2  size        = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, text);
    const ImVec2  position{
        std::round(place.min.x + (align.x * std::max(0.0f, room.x - size.x))),
        std::round(place.min.y + (align.y * std::max(0.0f, room.y - size.y)))
    };
    ImGui::GetWindowDrawList()->AddText(font, font_size, position, ImGui::GetColorU32(color), text);
}

auto region_button(const char* const label, const Dp_rectangle& region, const Button_look look, const char* const text) -> bool
{
    return region_button(label, Touch_place{region}, look, text);
}

auto region_button(const char* const label, const Touch_place& place, const Button_look look, const char* const text) -> bool
{
    const Button_colors colors   = get_button_colors(look);
    const float         rounding = (look == Button_look::flat) ? 0.0f : ImGui::GetStyle().FrameRounding;
    ImGui::SetCursorScreenPos(place.min);
    const bool        is_pressed = ImGui::InvisibleButton(label, place.get_size());
    const bool        is_held    = ImGui::IsItemActive();
    ImDrawList* const draw_list  = ImGui::GetWindowDrawList();
    draw_list->AddRectFilled(place.min, place.max, ImGui::GetColorU32(is_held ? ImGui::GetStyle().Colors[ImGuiCol_ButtonActive] : colors.fill), rounding);
    draw_list->AddRect      (place.min, place.max, ImGui::GetColorU32(colors.border), rounding, dp(1.0f));
    if (text != nullptr) {
        const float padding = dp(4.0f);
        Touch_place inner   = place;
        inner.min = ImVec2{inner.min.x + padding, inner.min.y + padding};
        inner.max = ImVec2{inner.max.x - padding, inner.max.y - padding};
        fitted_text(inner, usual_font_size, ImVec2{0.5f, 0.5f}, colors.text, text);
    }
    return is_pressed;
}

auto hexagon_item(const char* const label, const Touch_place& place) -> Hexagon_state
{
    ImGui::SetCursorScreenPos(place.min);
    ImGuiWindow* const window = ImGui::GetCurrentWindow();
    const ImGuiID      id     = window->GetID(label);
    const ImRect       box    {place.min, place.max};
    Hexagon_state      state;
    ImGui::ItemSize(box);
    if (window->SkipItems || !ImGui::ItemAdd(box, id, nullptr, ImGuiItemFlags_NoNav)) {
        return state;
    }
    const bool is_inside = is_in_hexagon(to_vec2(place.min), to_vec2(place.get_size()), to_vec2(ImGui::GetIO().MousePos));
    if (is_inside || (ImGui::GetActiveID() == id)) { // else the pointer stays free for a neighbor
        state.is_pressed = ImGui::ButtonBehavior(box, id, &state.is_hovered, &state.is_held) && is_inside;
    }
    ImGuiContext& g = *ImGui::GetCurrentContext(); // the name that the macro needs
    IMGUI_TEST_ENGINE_ITEM_INFO(id, label, g.LastItemData.StatusFlags);
    return state;
}

auto get_hexagon_corners(const Touch_place& place) -> std::array<ImVec2, 6>
{
    const float point  = get_hexagon_point_width(to_vec2(place.get_size()));
    const float middle = place.get_center().y;
    return std::array<ImVec2, 6>{{
        {place.min.x + point, place.min.y}, {place.max.x - point, place.min.y}, {place.max.x, middle},
        {place.max.x - point, place.max.y}, {place.min.x + point, place.max.y}, {place.min.x, middle}
    }};
}

void draw_hexagon(const Touch_place& place, const ImVec4& fill, const ImVec4& border, const float border_dp)
{
    const std::array<ImVec2, 6> corners   = get_hexagon_corners(place);
    ImDrawList* const           draw_list = ImGui::GetWindowDrawList();
    draw_list->AddConvexPolyFilled(corners.data(), 6, ImGui::GetColorU32(fill));
    draw_list->AddPolyline(corners.data(), 6, ImGui::GetColorU32(border), dp(border_dp), ImDrawFlags_Closed);
}

auto get_hexagon_text_place(const Touch_place& place) -> Touch_place
{
    const float inset = (0.6f * get_hexagon_point_width(to_vec2(place.get_size()))) + dp(3.0f);
    Touch_place inner = place;
    inner.min.x += inset;
    inner.max.x -= inset;
    return inner;
}

auto get_hexagon_line_place(const Touch_place& place, const float center_share, const float height_share) -> Touch_place
{
    const ImVec2 size     = place.get_size();
    const float  offset   = std::abs(center_share - 0.5f) + (0.35f * height_share);
    const float  inset    = (2.0f * offset * get_hexagon_point_width(to_vec2(size))) + dp(3.0f);
    const float  center_y = place.min.y + (center_share * size.y);
    Touch_place  line     = place;
    line.min = ImVec2{place.min.x + inset, center_y - (0.5f * height_share * size.y)};
    line.max = ImVec2{place.max.x - inset, center_y + (0.5f * height_share * size.y)};
    return line;
}

auto hexagon_button(const char* const label, const Touch_place& place, const Button_colors& colors, const Button_colors& held_colors, const char* const text) -> bool
{
    const Hexagon_state  state = hexagon_item(label, place);
    const Button_colors& shown = state.is_held ? held_colors : colors;
    draw_hexagon(place, shown.fill, shown.border, 1.5f);
    if (text != nullptr) {
        fitted_text(get_hexagon_text_place(place), usual_font_size, ImVec2{0.5f, 0.5f}, shown.text, text);
    }
    return state.is_pressed;
}

auto hexagon_button(const char* const label, const Touch_place& place, const Button_look look, const char* const text) -> bool
{
    return hexagon_button(label, place, get_button_colors(look), get_button_colors(Button_look::selected), text);
}

void draw_icon(ImFont* const icon_font, const ImVec2 center, const float size, const ImVec4& color, const char* const icon)
{
    const ImVec2 extent = icon_font->CalcTextSizeA(size, FLT_MAX, 0.0f, icon);
    ImGui::GetWindowDrawList()->AddText(
        icon_font, size, ImVec2{std::round(center.x - (0.5f * extent.x)), std::round(center.y - (0.5f * extent.y))}, ImGui::GetColorU32(color), icon
    );
}

void draw_arrow(const ImVec2 center, const float length, const float turn_degrees, const ImVec4& color)
{
    // Of an arrow with a length of 1 that points up
    constexpr std::array<glm::vec2, 3> head {{{0.0f, -0.5f}, {0.42f, 0.0f}, {-0.42f, 0.0f}}};
    constexpr std::array<glm::vec2, 4> shaft{{{-0.17f, -0.05f}, {0.17f, -0.05f}, {0.17f, 0.5f}, {-0.17f, 0.5f}}};
    const float angle  = turn_degrees * std::numbers::pi_v<float> / 180.0f;
    const float sine   = std::sin(angle);
    const float cosine = std::cos(angle);
    const auto turn = [&](const glm::vec2 point) -> ImVec2 {
        return to_imvec2(glm::vec2{center.x, center.y} + (length * glm::vec2{(point.x * cosine) - (point.y * sine), (point.x * sine) + (point.y * cosine)}));
    };
    const ImU32       packed_color = ImGui::GetColorU32(color);
    ImDrawList* const draw_list    = ImGui::GetWindowDrawList();
    draw_list->AddTriangleFilled(turn(head[0]), turn(head[1]), turn(head[2]), packed_color);
    draw_list->AddQuadFilled    (turn(shaft[0]), turn(shaft[1]), turn(shaft[2]), turn(shaft[3]), packed_color);
}

auto begin_region(const char* const name, const Dp_rectangle& region, const float padding_dp, const ImGuiWindowFlags extra_flags) -> bool
{
    const Touch_place place{region};
    ImGui::SetCursorScreenPos(place.min);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, dp(padding_dp)});
    const bool is_shown = ImGui::BeginChild(name, place.get_size(), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoSavedSettings | extra_flags);
    ImGui::PopStyleVar();
    ImGui::PushTextWrapPos(0.0f);
    return is_shown;
}

void end_region()
{
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
}

} // namespace power_deluxe
