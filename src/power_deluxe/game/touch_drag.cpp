#include "game/touch_panel.hpp"

#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "map_window.hpp"
#include "ui_scale.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace power_deluxe {

namespace {

// A finger that has gone less than this far has pressed what it went down on
constexpr float gesture_way_dp = 24.0f;

}

auto Touch_panel::can_drag() const -> bool
{
    const Player_control& control = m_game.get_control();
    return (m_tab == Touch_tab::unit) && (m_game.get_view_settings().move_gestures == Move_gestures::on) && is_available() &&
        m_game.is_commanding() && !m_game.get_recap().is_holding() && !m_game.is_turn_to_confirm() &&
        !m_game.get_fuel_question().has_value() && control.is_own_turn() && (control.get_aim().mode == Order_mode::none) && can_command_unit();
}

void Touch_panel::risk_question_imgui()
{
    constexpr const char* title = "Risky move";
    if (m_risky_direction && m_open_risk) {
        m_open_risk = false;
        ImGui::OpenPopup(title);
    }
    if (!begin_question(title)) {
        m_risky_direction.reset(); // Back closed the popup
        return;
    }
    if (!m_risky_direction || !can_drag()) {
        m_risky_direction.reset();
        ImGui::CloseCurrentPopup();
    } else {
        const direction_t direction = *m_risky_direction;
        ImGui::TextWrapped("%s", (m_directions[direction].risk == Step_risk::fuel)
            ? "The unit may run out of fuel before it can return."
            : "Entering this terrain may damage the unit.");
        const bool move = question_button("Move");
        same_line_for_question_button("Cancel");
        if (question_button("Cancel") || move) {
            m_risky_direction.reset();
            ImGui::CloseCurrentPopup();
            if (move) {
                m_game.tap_direction(direction);
            }
        }
    }
    end_question();
}

// ImGui has the finger, on a button too, until it has gone far enough to be a move gesture (doc/power_deluxe.md "Orders by touch")
auto Touch_panel::panel_drag_imgui() -> std::optional<direction_t>
{
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        m_drag.reset();
        m_panel_drag = can_drag() && !m_risky_direction && !m_map_window.get_card() && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    }
    if (!m_panel_drag) {
        return {};
    }
    if (!ImGui::IsMousePosValid() || !can_drag()) {
        m_drag.reset();
        m_panel_drag = false;
        return {};
    }
    const bool      is_down = io.MouseDown[ImGuiMouseButton_Left];
    const ImVec2    start   = io.MouseClickedPos[ImGuiMouseButton_Left];
    const glm::vec2 way     = glm::vec2{io.MousePos.x - start.x, io.MousePos.y - start.y} / get_pixels_per_dp();
    m_panel_drag = is_down;
    if (!m_drag && (glm::length(way) >= gesture_way_dp)) {
        m_drag.emplace();
        ImGui::ClearActiveID(); // the button under the finger is not pressed
    }
    if (!m_drag) {
        return {};
    }
    const bool had_direction = m_drag->direction.has_value();
    m_drag->update(way);
    if (!had_direction && m_drag->direction) {
        m_map_window.show_tile(m_game.get_control().get_selected_unit()->location);
    }
    if (is_down) {
        return {};
    }
    const std::optional<direction_t> direction = m_drag->direction;
    m_drag.reset();
    return direction;
}

void Touch_panel::move_by_gesture(const direction_t direction)
{
    const Direction_state& state = m_directions[direction];
    if ((state.risk == Step_risk::terrain_damage) ||
        ((state.risk == Step_risk::fuel) && (m_game.get_view_settings().fuel_warning != Fuel_warning::on))) {
        m_risky_direction = direction;
        m_open_risk = true;
    } else {
        m_game.tap_direction(direction);
    }
}

void Touch_panel::drag_imgui()
{
    if (!m_drag || !m_drag->direction) {
        return;
    }
    const Unit& unit = *m_game.get_control().get_selected_unit();
    const glm::vec2 origin = m_map_window.get_content_position();
    const glm::vec2 size = m_map_window.get_content_size();
    const std::optional<glm::vec2> selected = m_map_window.get_tile_center(unit.location);
    if (!selected) {
        return;
    }
    const glm::vec2 center = *selected;
    ImDrawList* const draw = ImGui::GetForegroundDrawList();
    const char* label = "";
    ImU32 color = IM_COL32(255, 222, 70, 255);
    constexpr ImU32 ink = IM_COL32(14, 20, 32, 245);
    float offset = dp(38);
    const direction_t direction = *m_drag->direction;
    const Direction_state& state = m_directions[direction];
    if (state.use == Direction_use::blocked) {
        color = IM_COL32(255, 108, 108, 255);
        label = state.reason;
    } else if (state.risk == Step_risk::fuel) {
        color = IM_COL32(219, 155, 255, 255);
        label = "Fuel risk";
    } else if (state.risk == Step_risk::terrain_damage) {
        color = IM_COL32(255, 147, 63, 255);
        label = "Terrain damage risk";
    } else if (state.use == Direction_use::attack) {
        color = IM_COL32(255, 108, 108, 255);
        label = "Attack";
    } else if (state.use == Direction_use::load) {
        label = "Load";
    } else if (state.use == Direction_use::unload) {
        label = "Unload";
    }
    const float angle = static_cast<float>(direction) * (std::numbers::pi_v<float> / 3.0f);
    const glm::vec2 axis{std::sin(angle), -std::cos(angle)};
    const glm::vec2 side{-axis.y, axis.x};
    const float length = std::clamp(12.0f * m_map_window.get_zoom(), dp(36.0f), dp(88.0f));
    offset = (axis.y > 0.0f) ? -dp(38) : dp(38);
    const auto point = [&](const float along, const float across) -> ImVec2 {
        const glm::vec2 p = center + (length * ((along * axis) + (across * side)));
        return {p.x, p.y};
    };
    draw->AddLine(point(0.12f, 0), point(0.72f, 0), ink, dp(10));
    draw->AddTriangleFilled(point(1.05f, 0), point(0.58f, -0.29f), point(0.58f, 0.29f), ink);
    draw->AddLine(point(0.12f, 0), point(0.72f, 0), color, dp(5));
    draw->AddTriangleFilled(point(0.97f, 0), point(0.64f, -0.19f), point(0.64f, 0.19f), color);
    if (*label != '\0') {
        const ImVec2 text = ImGui::CalcTextSize(label);
        const float padding = dp(6);
        const float x = std::max(origin.x + padding, std::min(center.x - (0.5f * text.x), origin.x + size.x - text.x - padding));
        const float top = center.y + offset - ((offset < 0.0f) ? text.y : 0.0f);
        const float y = std::max(origin.y + padding, std::min(top, origin.y + size.y - text.y - padding));
        draw->AddRectFilled({x - padding, y - padding}, {x + text.x + padding, y + text.y + padding}, ink, padding);
        draw->AddText({x, y}, color, label);
    }
}

} // namespace power_deluxe
