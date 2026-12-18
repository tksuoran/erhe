#include "menu_window.hpp"

#include "new_game_window.hpp"
#include "map.hpp"
#include "map_window.hpp"
#include "tiles.hpp"
#include "tile_renderer.hpp"
#include "game/game.hpp"
#include "map_editor/map_editor.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <random>

namespace hextiles {

New_game_window::New_game_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Map_editor&                  map_editor,
    Map_window&                  map_window,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer,
    Tiles&                       tiles
)
    : Imgui_window   {imgui_renderer, imgui_windows, "New Game", "new_game"}
    , m_game         {game}
    , m_map_editor   {map_editor}
    , m_map_window   {map_window}
    , m_menu_window  {menu_window}
    , m_tile_renderer{tile_renderer}
    , m_tiles        {tiles}
{
    m_player_names.push_back("Player 1");
    m_player_names.push_back("Player 2");
    hide_window();
}

void New_game_window::open()
{
    std::random_device random_device;
    m_parameters.seed = random_device();
    update_layout();
    show_window();
}

void New_game_window::update_layout()
{
    // TODO for now, map editor is used to select the map
    m_layout_result = make_city_layout(
        m_tiles,
        *m_map_editor.get_map(),
        m_parameters,
        static_cast<int>(m_player_names.size()),
        m_layout
    );
}

void New_game_window::start()
{
    m_layout_result = m_game.new_game(*m_map_editor.get_map(), m_parameters, m_player_names);
    if (m_layout_result != Setup_result::ok) {
        return;
    }
    hide_window();
    m_map_window.show_window();
    m_game.show_window();
}

namespace {

void readonly_int(const char* label, int value)
{
    ImGui::DragInt(label, &value, 0, value, value, "%d", ImGuiSliderFlags_NoInput);
}

}

void New_game_window::imgui()
{
    constexpr ImVec2 button_size{110.0f, 0.0f};

    bool changed         = false;
    int player_number    = 1;
    int player_to_remove = 0;
    for (auto& player_name : m_player_names) {
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(player_number - 1, 2), 2);
        ImGui::SameLine();

        auto label = fmt::format("Name of player {}", player_number);
        // TODO Fix string input text
        ImGui::InputText(label.c_str(), &player_name);
        if (m_player_names.size() > 2) {
            ImGui::SameLine();
            auto remove_button_label = fmt::format("Remove##remove-player-{}", player_number);
            if (ImGui::SmallButton(remove_button_label.c_str())) {
                player_to_remove = player_number;
            }
        }
        ++player_number;
    }
    if (player_to_remove > 0) {
        m_player_names.erase(m_player_names.begin() + player_to_remove - 1);
        changed = true;
    }
    if (m_player_names.size() < max_player_count) {
        if (ImGui::SmallButton("Add Player")) {
            m_player_names.push_back("Mr. Smith");
            changed = true;
        }
    }

    ImGui::PushItemWidth(80.0f);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    constexpr float drag_speed = 0.2f;

    constexpr int city_limit = max_city_count / 2;
    Game_parameters& p = m_parameters;
    changed |= ImGui::InputScalar("Seed", ImGuiDataType_U64, &p.seed);
    changed |= ImGui::DragInt("Number of Coastal Cities",  &p.coastal_city_count,    drag_speed, 0, city_limit);
    changed |= ImGui::DragInt("Number of Land Cities",     &p.land_city_count,       drag_speed, 0, city_limit);
    changed |= ImGui::DragInt("Minimum City Distance",     &p.minimum_city_distance, drag_speed, 1, 15);
    changed |= ImGui::DragInt("Number of Starting Cities", &p.starting_city_count,   drag_speed, 1, 10);
    changed |= ImGui::DragInt("Protection Turn Count",     &p.protection_turn_count, drag_speed, 0, 20);
    changed |= ImGui::DragInt("Starting Technology Level", &p.starting_technology,   drag_speed, 0, 66);
    changed |= ImGui::DragInt("Technology Factor",         &p.technology_factor,     drag_speed, 5, 20);
    changed |= ImGui::DragInt("Production Factor",         &p.production_factor,     drag_speed, 5, 20);
    ImGui::Checkbox("Reveal Map", &m_reveal_map);

    if (changed) {
        update_layout();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    readonly_int("Generated coastal cities",           m_layout.coastal_city_count);
    readonly_int("Generated land cities",              m_layout.land_city_count);
    readonly_int("Minimum player start city distance", m_layout.minimum_start_city_distance);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    const bool can_start = (m_layout_result == Setup_result::ok);
    ImGui::BeginDisabled(!can_start);
    const bool start_pressed = ImGui::Button("Start", button_size);
    ImGui::EndDisabled();
    if (!can_start) {
        ImGui::TextUnformatted(c_str(m_layout_result));
    }
    if (start_pressed) {
        start();
    }

    if (ImGui::Button("Back to Menu", button_size)) {
        m_menu_window.show_menu();
    }

    ImGui::PopItemWidth();
}

} // namespace hextiles
