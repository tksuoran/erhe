#include "touch_ui.hpp"

#include "page_window.hpp"
#include "ui_scale.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace hextiles {

namespace {

constexpr float usual_font_size = 16.0f;

[[nodiscard]] auto to_imvec2(const glm::vec2 value) -> ImVec2
{
    return ImVec2{value.x, value.y};
}

class Button_colors
{
public:
    ImVec4 fill;
    ImVec4 border;
    ImVec4 text;
};

[[nodiscard]] auto get_colors(const Button_look look) -> Button_colors
{
    const ImVec4* const colors = ImGui::GetStyle().Colors;
    switch (look) {
        case Button_look::disabled: return Button_colors{ImVec4{0.118f, 0.145f, 0.184f, 1.0f}, ImVec4{0.227f, 0.271f, 0.333f, 1.0f}, ImVec4{0.455f, 0.514f, 0.596f, 1.0f}};
        case Button_look::selected: return Button_colors{colors[ImGuiCol_ButtonActive], ImVec4{0.56f, 0.76f, 1.00f, 1.0f}, colors[ImGuiCol_Text]};
        case Button_look::go:       return Button_colors{ImVec4{0.91f, 0.72f, 0.20f, 1.0f}, ImVec4{1.00f, 0.87f, 0.49f, 1.0f}, ImVec4{0.09f, 0.07f, 0.04f, 1.0f}};
        case Button_look::flat:     return Button_colors{ImVec4{0.0f, 0.0f, 0.0f, 0.0f}, ImVec4{0.0f, 0.0f, 0.0f, 0.0f}, colors[ImGuiCol_Text]};
        default:                    return Button_colors{colors[ImGuiCol_Button], colors[ImGuiCol_Border], colors[ImGuiCol_Text]};
    }
}

}

void Touch_ui::update_layout(const glm::vec2 window_size, const glm::vec2 safe_position, const glm::vec2 safe_size, const float pixels_per_dp)
{
    m_layout = get_touch_layout(
        window_size / pixels_per_dp,
        Dp_rectangle{.position = safe_position / pixels_per_dp, .size = safe_size / pixels_per_dp}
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
    ImFont* const font        = ImGui::GetFont();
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
    const Touch_place   place{region};
    const Button_colors colors   = get_colors(look);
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

auto begin_region(const char* const name, const Dp_rectangle& region) -> bool
{
    const Touch_place place{region};
    ImGui::SetCursorScreenPos(place.min);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, dp(8.0f)});
    const bool is_shown = ImGui::BeginChild(name, place.get_size(), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    ImGui::PushTextWrapPos(0.0f);
    return is_shown;
}

void end_region()
{
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
}

} // namespace hextiles
