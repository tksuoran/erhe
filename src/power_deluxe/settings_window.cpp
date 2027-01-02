#include "settings_window.hpp"

#include "android_activity.hpp"
#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "power_deluxe_settings.hpp"
#include "map_window.hpp"
#include "touch_ui.hpp"
#include "tile_renderer.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace power_deluxe {

Settings_window::Settings_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Power_deluxe_settings&           settings,
    Tile_renderer&               tile_renderer,
    Map_window&                  map_window
)
    : Page_window   {imgui_renderer, imgui_windows, "Settings", "settings"}
    , m_game         {game}
    , m_settings     {settings}
    , m_tile_renderer{tile_renderer}
    , m_map_window   {map_window}
{
    hide_window();
}

void Settings_window::set_font_size(const float font_size)
{
    m_settings.imgui.font_size = font_size;
    m_settings.apply_ui_font(m_imgui_renderer, erhe::imgui::Layout_scaling::scale);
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
    ImGui::SetNextItemWidth(is_page() ? get_row_field_width() : get_combo_width(200.0f));
    if (ImGui::BeginCombo(is_page() ? "##Tile Set" : "Tile Set", preview)) {
        for (const Terrain_set_entry& set : sets) {
            const bool is_selected = (set.directory == current);
            if (row_selectable(set.name.c_str(), is_selected) && !is_selected) {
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
    ImGui::SetItemTooltip("The images of the terrain on the map and in the windows; the sets are in res/power_deluxe/tilesets");
}

void Settings_window::store(const View_settings& settings)
{
    m_game.set_view_settings(settings);
    m_game.save_view_settings();
}

void Settings_window::on_page_opened()
{
    m_entry.reset();
    m_has_motor = has_vibration_motor();
}

auto Settings_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.wide_page_body;
}

void Settings_window::display_imgui()
{
    ImGui::SeparatorText("Display");
    int font_size = static_cast<int>(std::lround(m_settings.imgui.font_size));
    if (stepper_row(m_entry, "UI Font Size", font_size, static_cast<int>(smallest_ui_font_size), static_cast<int>(largest_ui_font_size))) {
        set_font_size(static_cast<float>(font_size));
        m_game.save_view_settings();
    }
    ImGui::TextUnformatted("Sample: Turn 12, Red player");
    ImGui::BeginDisabled(m_settings.imgui.font_size == default_ui_font_size);
    if (push_button("Reset", ImVec2{ImGui::GetContentRegionAvail().x, 0.0f})) {
        set_font_size(default_ui_font_size);
        m_game.save_view_settings();
    }
    ImGui::EndDisabled();
    begin_row("Tile Set", ImVec2{get_row_field_width(), ImGui::GetFrameHeight()});
    tile_set_combo();
    end_row();
}

void Settings_window::map_imgui()
{
    ImGui::SeparatorText("Map");
    View_settings settings = m_game.get_view_settings();
    for (const Mark_option& option : c_mark_options) {
        const bool is_on = (settings.*option.display) == Mark_display::on;
        if (switch_row(option.label, is_on)) {
            settings.*option.display = is_on ? Mark_display::off : Mark_display::on;
            store(settings);
        }
    }
    constexpr std::array<const char*, 3> c_grids{"Off", "Kind 1", "Kind 2"}; // in the order of Grid_display
    begin_row("Grid", ImVec2{get_row_field_width(), ImGui::GetFrameHeight()});
    ImGui::SetNextItemWidth(get_row_field_width());
    if (ImGui::BeginCombo("##grid", c_grids[static_cast<std::size_t>(settings.grid)])) {
        for (std::size_t i = 0; i < c_grids.size(); ++i) {
            const Grid_display grid = static_cast<Grid_display>(i);
            if (row_selectable(c_grids[i], grid == settings.grid)) {
                settings.grid = grid;
                store(settings);
                m_map_window.set_grid(grid);
            }
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Grid");
    }
    end_row();
}

void Settings_window::play_imgui()
{
    ImGui::SeparatorText("Play");
    View_settings settings = m_game.get_view_settings();
    if (switch_row(c_animation_label, settings.animation == Animation_mode::on)) {
        settings.animation = (settings.animation == Animation_mode::on) ? Animation_mode::off : Animation_mode::on;
        store(settings);
    }
    if (switch_row(c_pulse_label, settings.selection == Selection_style::pulse)) {
        settings.selection = (settings.selection == Selection_style::pulse) ? Selection_style::blink : Selection_style::pulse;
        store(settings);
    }
    explanation(c_pulse_tooltip);
    if (switch_row(c_recap_label, settings.recap_start == Recap_start::at_once)) {
        settings.recap_start = (settings.recap_start == Recap_start::at_once) ? Recap_start::by_hand : Recap_start::at_once;
        store(settings);
    }
    explanation("What you saw of the others since your last turn");
    begin_row("Recap Speed", ImVec2{get_row_field_width(), ImGui::GetFrameHeight()});
    ImGui::SetNextItemWidth(get_row_field_width());
    if (ImGui::BeginCombo("##recap_speed", c_str(settings.recap_speed))) {
        for (int i = 0; i < recap_speed_count; ++i) {
            const Recap_speed speed = static_cast<Recap_speed>(i);
            if (row_selectable(c_str(speed), speed == settings.recap_speed)) {
                settings.recap_speed = speed;
                store(settings);
            }
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Recap Speed");
    }
    end_row();
    if (switch_row(c_fuel_warning_label, settings.fuel_warning == Fuel_warning::on)) {
        settings.fuel_warning = (settings.fuel_warning == Fuel_warning::on) ? Fuel_warning::off : Fuel_warning::on;
        store(settings);
    }
    explanation("Asks before a unit flies where its fuel does not bring it back");
    if (is_page()) {
        if (switch_row(c_move_gestures_label, settings.move_gestures == Move_gestures::on)) {
            settings.move_gestures = (settings.move_gestures == Move_gestures::on) ? Move_gestures::off : Move_gestures::on;
            store(settings);
        }
        explanation("A drag on the side of the screen moves the selected unit");
    }
}

void Settings_window::sound_imgui()
{
    ImGui::SeparatorText("Sound");
    View_settings settings = m_game.get_view_settings();
    if (switch_row(c_sound_label, settings.sound == Sound_mode::on)) {
        settings.sound = (settings.sound == Sound_mode::on) ? Sound_mode::off : Sound_mode::on;
        store(settings);
    }
    if (stepper_row(m_entry, "Volume", settings.volume, 0, 100, 10)) {
        store(settings);
    }
}

void Settings_window::vibration_imgui()
{
    ImGui::SeparatorText("Vibration");
    View_settings settings = m_game.get_view_settings();
    const bool    is_on    = settings.press_vibration == Press_vibration::on;
    ImGui::BeginDisabled(!m_has_motor);
    if (switch_row(c_vibration_label, is_on)) {
        settings.press_vibration = is_on ? Press_vibration::off : Press_vibration::on;
        store(settings);
    }
    ImGui::BeginDisabled(!is_on);
    if (stepper_row(m_entry, "Strength", settings.vibration_strength, least_vibration_strength, 100, 10)) {
        store(settings); // before the press is answered, which so shows the new strength
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (!m_has_motor) {
        explanation("This device has no motor for it");
    }
}

void Settings_window::page_imgui()
{
    const Page_columns columns = get_page_columns(get_page_layout().wide_page_body, 0.0f);
    if (begin_region("##left", columns.left)) {
        display_imgui();
        map_imgui();
    }
    end_region();
    if (begin_region(columns.right_name, columns.right)) {
        play_imgui();
        sound_imgui();
        vibration_imgui();
    }
    end_region();
}

void Settings_window::content_imgui()
{
    if (is_page()) {
        page_imgui();
        return;
    }
    ImGui::SeparatorText("User Interface");
    float font_size = m_settings.imgui.font_size;
    ImGui::SetNextItemWidth(get_field_width(140.0f));
    const bool is_changed = ImGui::DragFloat("UI Font Size", &font_size, 0.1f, smallest_ui_font_size, largest_ui_font_size, "%.1f", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemActivated()) {
        m_imgui_renderer.begin_layout_scaling(); // back at the first size, the windows are as they were
    }
    if (is_changed) {
        set_font_size(font_size);
    }
    if (ImGui::IsItemDeactivated()) {
        m_imgui_renderer.end_layout_scaling();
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
    ImGui::TextDisabled("Scale %.2f", m_settings.imgui.scale_factor);

    ImGui::SeparatorText("Map");
    tile_set_combo();
}

} // namespace power_deluxe
