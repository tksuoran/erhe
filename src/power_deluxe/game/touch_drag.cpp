#include "game/touch_panel.hpp"

#include "game/city_view.hpp"
#include "game/game.hpp"
#include "game/selection_window.hpp"
#include "game/ui_style.hpp"
#include "map_window.hpp"
#include "tiles.hpp"
#include "ui_scale.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace power_deluxe {

auto Touch_panel::can_drag() const -> bool
{
    const Player_control& control = m_game.get_control();
    if (!is_available() || !m_game.is_commanding() || m_game.get_recap().is_holding() ||
        m_game.is_turn_to_confirm() || m_game.get_fuel_question().has_value() ||
        !control.is_own_turn() || (control.get_aim().mode != Order_mode::none)) {
        return false;
    }
    return ((m_tab == Touch_tab::unit) && can_command_unit()) ||
           ((m_tab == Touch_tab::city) && (get_city_view().city != no_unit_id) && (m_selection_window.get_selected_city() != nullptr));
}

auto Touch_panel::drag_product() const -> const Product_state*
{
    const Unit* const city = m_selection_window.get_selected_city();
    const std::vector<Product_state>& products = get_city_view().products;
    const int count = static_cast<int>(products.size());
    for (int i = 0; i < count; ++i) {
        if (products[i].type != city->production) {
            continue;
        }
        for (int n = 1; n < count; ++n) {
            const Product_state& candidate = products[(i + count + (n * m_drag->product_step)) % count];
            if (candidate.block == Product_block::none) {
                return &candidate;
            }
        }
        break;
    }
    return nullptr;
}

auto Touch_panel::on_drag(const erhe::window::Gesture_phase phase, const glm::vec2 way_dp) -> bool
{
    using erhe::window::Gesture_phase;
    if (phase == Gesture_phase::begin) {
        // The finger left after a pinch starts a zero-length pan.
        if (m_drag || (way_dp == glm::vec2{0.0f}) || !can_drag() || m_risky_direction || m_map_window.get_card()) {
            return false;
        }
        m_drag.emplace();
    }
    if (!m_drag) {
        return false;
    }
    if ((phase == Gesture_phase::cancel) || !can_drag()) {
        m_drag.reset();
        return true;
    }
    const bool had_direction = m_drag->direction.has_value();
    m_drag->update(way_dp);
    if (!had_direction && m_drag->direction) {
        m_map_window.show_tile(m_game.get_control().get_selected_unit()->location);
    }
    if (phase != Gesture_phase::end) {
        return true;
    }
    const std::optional<direction_t> direction = m_drag->direction;
    const Product_state* const product = (direction && (m_tab == Touch_tab::city)) ? drag_product() : nullptr;
    m_drag.reset();
    if (product != nullptr) {
        tap_product(*product);
    } else if (direction && (m_tab == Touch_tab::unit)) {
        const Direction_state& state = m_directions[*direction];
        if ((state.risk == Step_risk::terrain_damage) ||
            ((state.risk == Step_risk::fuel) && (m_game.get_view_settings().fuel_warning != Fuel_warning::on))) {
            m_risky_direction = direction;
            m_open_risk = true;
        } else {
            m_game.tap_direction(*direction);
        }
    }
    return true;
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

// ImGui owns the panel. Its empty space is available after the buttons and scroll regions have had the press.
void Touch_panel::panel_drag_imgui()
{
    using erhe::window::Gesture_phase;
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const ImGuiWindow* const hovered = ImGui::GetCurrentContext()->HoveredWindow;
        m_panel_drag = !m_drag && can_drag() && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
            !ImGui::IsAnyItemHovered() && !ImGui::IsAnyItemActive() && (hovered != nullptr) &&
            (((hovered->Flags & ImGuiWindowFlags_NoScrollWithMouse) != 0) || ((hovered->ScrollMax.x == 0.0f) && (hovered->ScrollMax.y == 0.0f)));
    }
    if (!m_panel_drag) {
        return;
    }
    if (!ImGui::IsMousePosValid() || !can_drag()) {
        m_drag.reset();
        m_panel_drag = false;
        return;
    }
    const ImVec2 start = io.MouseClickedPos[ImGuiMouseButton_Left];
    const glm::vec2 way = glm::vec2{io.MousePos.x - start.x, io.MousePos.y - start.y} / get_pixels_per_dp();
    if (!m_drag && (glm::length(way) > 8.0f)) {
        m_panel_drag = on_drag(Gesture_phase::begin, way);
    }
    if (m_panel_drag && m_drag) {
        static_cast<void>(on_drag(io.MouseDown[ImGuiMouseButton_Left] ? Gesture_phase::change : Gesture_phase::end, way));
    }
    if (!io.MouseDown[ImGuiMouseButton_Left]) {
        m_panel_drag = false;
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
    if (m_tab == Touch_tab::city) {
        const Product_state* const product = drag_product();
        if (product == nullptr) {
            return;
        }
        label = (product->type == Unit_none) ? "None" : m_game.get_control().get_tiles()->get_unit_type(product->type).name.c_str();
    } else {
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
    }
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
