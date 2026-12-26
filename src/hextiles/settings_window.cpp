#include "settings_window.hpp"

#include "game/game.hpp"
#include "hextiles_settings.hpp"
#include "tile_renderer.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>

#include <algorithm>

namespace hextiles {

Settings_window::Settings_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Hextiles_settings&           settings,
    Tile_renderer&               tile_renderer
)
    : Imgui_window   {imgui_renderer, imgui_windows, "Settings", "settings"}
    , m_game         {game}
    , m_settings     {settings}
    , m_tile_renderer{tile_renderer}
{
    hide_window();
}

void Settings_window::set_font_size(const float font_size)
{
    m_settings.imgui.font_size = font_size;
    m_settings.apply_ui_font(m_imgui_renderer);
    View_settings view_settings = m_game.get_view_settings();
    view_settings.ui_font_size = font_size;
    m_game.set_view_settings(view_settings);
}

void Settings_window::set_tile_set(const std::string& name)
{
    View_settings view_settings = m_game.get_view_settings();
    view_settings.tile_set = name;
    m_game.set_view_settings(view_settings);
    m_game.save_view_settings();
    m_tile_renderer.request_terrain_set(name);
}

void Settings_window::tile_set_combo()
{
    const std::string&                    current = m_game.get_view_settings().tile_set;
    const std::vector<Terrain_set_entry>& sets    = m_tile_renderer.get_terrain_sets();
    const char*                           preview = current.c_str();
    for (const Terrain_set_entry& set : sets) {
        if (set.directory == current) {
            preview = set.name.c_str();
        }
    }
    ImGui::SetNextItemWidth(scaled(200.0f));
    if (ImGui::BeginCombo("Tile Set", preview)) {
        for (const Terrain_set_entry& set : sets) {
            const bool is_selected = (set.directory == current);
            if (ImGui::Selectable(set.name.c_str(), is_selected, ImGuiSelectableFlags_None, ImVec2{0.0f, get_touch_item_size()}) && !is_selected) {
                set_tile_set(set.directory);
            }
            if (is_selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Tile Set"); // ImGui tells the recorder no label of a combo
    }
    ImGui::SetItemTooltip("The images of the terrain on the map and in the windows; the sets are in res/hextiles/tilesets");
}

void Settings_window::imgui()
{
    ImGui::SeparatorText("User Interface");
    float font_size = m_settings.imgui.font_size;
    ImGui::SetNextItemWidth(scaled(140.0f));
    if (ImGui::DragFloat("UI Font Size", &font_size, 0.1f, smallest_ui_font_size, largest_ui_font_size, "%.1f", ImGuiSliderFlags_AlwaysClamp)) {
        set_font_size(font_size);
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        m_game.save_view_settings();
    }
    ImGui::SetItemTooltip("Of the text, and with it of the buttons and images in all windows. The scale of the display comes on top.");
    ImGui::BeginDisabled(font_size == default_ui_font_size);
    if (ImGui::Button("Reset")) {
        set_font_size(default_ui_font_size);
        m_game.save_view_settings();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("Display scale %.2f", m_settings.imgui.scale_factor);

    ImGui::SeparatorText("Map");
    tile_set_combo();

    if (get_ui_mode() == Ui_mode::touch) { // in place of the close button, which is too small for a finger
        ImGui::Separator();
        if (ImGui::Button("Close", ImVec2{std::max(scaled(130.0f), get_touch_item_size()), 0.0f})) {
            hide_window();
        }
    }
}

auto Settings_window::flags() -> ImGuiWindowFlags
{
    // In touch mode as large as its content, without a resize grip
    return (get_ui_mode() == Ui_mode::touch) ? ImGuiWindowFlags_AlwaysAutoResize : ImGuiWindowFlags_None;
}

auto Settings_window::has_close_button() const -> bool
{
    return get_ui_mode() != Ui_mode::touch;
}

} // namespace hextiles
