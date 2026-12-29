#include "game/hex_info_window.hpp"

#include "game/map_presenter.hpp"
#include "power_deluxe_log.hpp"
#include "map_window.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>

namespace power_deluxe {

namespace {

constexpr const char* hex_info_title = "Hex Info";
constexpr float       hex_info_lines = 4.0f;

}

Hex_info_window::Hex_info_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Map_window&                  map_window,
    Map_presenter&               map_presenter
)
    : Imgui_window   {imgui_renderer, imgui_windows, hex_info_title, "hex_info"}
    , m_map_window   {map_window}
    , m_map_presenter{map_presenter}
{
    set_initial_placement("", 0.6f, 0.12f);
    hide_window();
}

auto Hex_info_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoScrollbar;
}

// Without a place of its own in the stored layout, the dock node of the map is split for it, once the map is docked
void Hex_info_window::on_begin()
{
    if (m_is_placed) {
        return;
    }
    if (!m_has_checked_settings) {
        m_has_checked_settings = true;
        if (ImGui::FindWindowSettingsByID(ImHashStr(hex_info_title)) != nullptr) {
            m_is_placed = true; // the stored layout has it
            return;
        }
    }
    const ImGuiWindow* const map = ImGui::FindWindowByName(m_map_window.get_title().c_str());
    if ((map == nullptr) || (map->DockId == 0) || (ImGui::DockBuilderGetNode(map->DockId) == nullptr)) {
        return; // floating until the map is docked
    }
    m_is_placed = true;
    const ImGuiStyle& style  = ImGui::GetStyle();
    const float       height = ImGui::GetFrameHeight() + (hex_info_lines * ImGui::GetTextLineHeightWithSpacing()) + (2.0f * style.WindowPadding.y);
    const float       ratio  = std::clamp(height / std::max(1.0f, ImGui::DockBuilderGetNode(map->DockId)->Size.y), 0.05f, 0.5f);
    ImGuiID           map_part{0};
    const ImGuiID     info_part = ImGui::DockBuilderSplitNode(map->DockId, ImGuiDir_Down, ratio, nullptr, &map_part);
    ImGui::DockBuilderDockWindow(hex_info_title, info_part);
    ImGui::DockBuilderFinish(ImGui::DockNodeGetRootNode(ImGui::DockBuilderGetNode(info_part))->ID);
    log_map_window->info("Hex Info is docked below the map, {} pixels high", height);
}

void Hex_info_window::imgui()
{
    m_map_presenter.hover_imgui(m_map_window.get_hover_tile_position(), Hex_info_layout::columns);
}

} // namespace power_deluxe
