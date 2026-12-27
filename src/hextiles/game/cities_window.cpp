#include "game/cities_window.hpp"

#include "game/product_combo.hpp"
#include "game/ui_style.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "map_view_source.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "touch_layout.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace hextiles {

namespace {

constexpr int image_scale = 2;

enum class Column : int {
    city = 0,
    owner,
    place,
    size,
    fields,
    hit_points,
    product,
    progress,
    ready
};
constexpr int column_count = 9;

constexpr int touch_image_scale = 3;

// What each makes and how far it is first; those that do not fit are left out
constexpr std::array<Touch_column, 8> c_touch_columns{{
    {static_cast<int>(Column::city),       "City",     ""},
    {static_cast<int>(Column::product),    "Makes",    "Air Transport Wm"},
    {static_cast<int>(Column::ready),      "Ready in", "waits for room"},
    {static_cast<int>(Column::progress),   "Progress", "888 / 888 mmm"},
    {static_cast<int>(Column::hit_points), "HP",       "88 / 88"},
    {static_cast<int>(Column::size),       "Size",     "88"},
    {static_cast<int>(Column::fields),     "Fields",   "8 / 8"},
    {static_cast<int>(Column::place),      "Hex",      "188, 88"}
}};

}

Cities_window::Cities_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Player_control&              control,
    Tile_renderer&               tile_renderer
)
    : Page_window   {imgui_renderer, imgui_windows, "Cities", "cities"}
    , m_source       {&control}
    , m_control      {&control}
    , m_tile_renderer{tile_renderer}
    , m_list         {
        [this](const Unit& unit) -> bool { return is_city(*m_source->get_tiles(), unit); },
        [this](const Unit& a, const Unit& b, const int column) -> int { return compare(a, b, column); }
    }
{
    set_initial_placement("", 0.4f, 0.4f);
    hide_window();
}

void Cities_window::set_source(Map_view_source& source, Player_control* const control)
{
    m_source  = &source;
    m_control = control;
    m_list.on_change();
}

void Cities_window::on_change()
{
    m_list.on_change();
}

auto Cities_window::window_flags() const -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs; // the keys are those of the map
}

auto Cities_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.wide_page_body;
}

auto Cities_window::has_content() const -> bool
{
    return m_source->get_view() != nullptr;
}

auto Cities_window::get_field_count(const Unit& city) const -> int
{
    return count_city_fields(*m_source->get_tiles(), m_source->get_view()->known_terrain.terrain, city.location);
}

auto Cities_window::get_time(const Unit& city) const -> int
{
    return std::max(1, get_production_time(*m_source->get_tiles(), m_source->get_view()->known_terrain.terrain, city, city.production, m_source->get_view()->parameters.production_factor));
}

auto Cities_window::get_production_turns_left(const Unit& city) const -> int
{
    return (city.production == Unit_none) ? std::numeric_limits<int>::max() : (std::max(1, get_time(city) - city.production_progress) + city.pause_turns_left);
}

auto Cities_window::compare(const Unit& a, const Unit& b, const int column) const -> int
{
    const Tiles& tiles = *m_source->get_tiles();
    switch (static_cast<Column>(column)) {
        case Column::city:       return a.name.compare(b.name);
        case Column::owner:      return a.player - b.player;
        case Column::place:      return (a.location.x != b.location.x) ? (a.location.x - b.location.x) : (a.location.y - b.location.y);
        case Column::size:       return tiles.get_unit_type(a.type).city_size - tiles.get_unit_type(b.type).city_size;
        case Column::fields:     return get_field_count(a) - get_field_count(b);
        case Column::hit_points: return a.hit_points - b.hit_points;
        case Column::product:    return tiles.get_unit_type(a.production).name.compare(tiles.get_unit_type(b.production).name);
        case Column::progress: {
            const int64_t left  = (a.production == Unit_none) ? -1 : (static_cast<int64_t>(a.production_progress) * 1000 / get_time(a));
            const int64_t right = (b.production == Unit_none) ? -1 : (static_cast<int64_t>(b.production_progress) * 1000 / get_time(b));
            return (left < right) ? -1 : ((left > right) ? 1 : 0);
        }
        case Column::ready: {
            const int left  = get_production_turns_left(a);
            const int right = get_production_turns_left(b);
            return (left < right) ? -1 : ((left > right) ? 1 : 0);
        }
        default: return 0;
    }
}

void Cities_window::city_row(const Player_view& view, const Unit& city)
{
    const Tiles&      tiles         = *m_source->get_tiles();
    const Unit_type&  type          = tiles.get_unit_type(city.type);
    const Unit* const selected_unit = m_source->get_selected_unit();
    ImGui::PushID(static_cast<int>(city.id));
    ImGui::TableNextRow(ImGuiTableRowFlags_None, Tile_renderer::get_image_size(image_scale).y);
    ImGui::TableNextColumn();
    const bool is_selected = (selected_unit != nullptr) && (selected_unit->id == city.id);
    if (row_selectable(city.name.empty() ? "City" : city.name.c_str(), is_selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
        m_source->pick_unit(city.id);
    }
    if (ImGui::TableNextColumn()) {
        align_text_to_row();
        ImGui::TextUnformatted(view.players[static_cast<std::size_t>(city.player)].name.c_str());
    }
    ImGui::TableNextColumn();
    align_text_to_row(); // and the columns after it
    ImGui::Text("%d, %d", city.location.x, city.location.y);
    ImGui::TableNextColumn();
    ImGui::Text("%d", type.city_size);
    ImGui::TableNextColumn();
    ImGui::Text("%d / %d", get_field_count(city), max_city_field_count);
    ImGui::TableNextColumn();
    ImGui::Text("%d / %d", city.hit_points, type.hit_points);
    ImGui::TableNextColumn();
    product_imgui(view, city);
    if (city.production == Unit_none) {
        ImGui::TableNextColumn();
        ImGui::TableNextColumn();
        ImGui::PopID();
        return;
    }
    ImGui::TableNextColumn();
    const int time = get_time(city);
    std::array<char, 32> overlay;
    *fmt::format_to_n(overlay.data(), overlay.size() - 1, "{} / {}", city.production_progress, time).out = '\0';
    ImGui::ProgressBar(static_cast<float>(city.production_progress) / static_cast<float>(time), ImVec2{scaled(160.0f), 0.0f}, overlay.data());
    ImGui::TableNextColumn();
    if ((city.production_progress >= time) && (city.pause_turns_left == 0)) {
        ImGui::TextColored(warning_color, "waits for room");
    } else {
        const int turns_left = get_production_turns_left(city);
        ImGui::Text("%d turn%s", turns_left, (turns_left == 1) ? "" : "s");
    }
    ImGui::PopID();
}

void Cities_window::product_imgui(const Player_view& view, const Unit& city)
{
    const Tiles& tiles   = *m_source->get_tiles();
    const bool   is_idle = city.production == Unit_none;
    if (!is_idle) {
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(city.player, city.production), image_scale);
    } else {
        ImGui::Dummy(ImVec2{Tile_renderer::get_image_size(image_scale).x, 1.0f}); // the combos stay in line
    }
    ImGui::SameLine();
    if (m_control != nullptr) {
        product_combo(*m_control, view, tiles, m_tile_renderer, city, "##product", "Product", get_combo_width(160.0f));
    } else if (is_idle) {
        ImGui::TextColored(warning_color, "Nothing");
    } else {
        ImGui::TextUnformatted(tiles.get_unit_type(city.production).name.c_str());
    }
}

void Cities_window::touch_city_row(const Unit& city, const int shown_count)
{
    const Tiles&      tiles         = *m_source->get_tiles();
    const Unit_type&  type          = tiles.get_unit_type(city.type);
    const Unit* const selected_unit = m_source->get_selected_unit();
    const ImVec4&     text_color    = ImGui::GetStyle().Colors[ImGuiCol_Text];
    const bool        is_idle       = city.production == Unit_none;
    const int         time          = is_idle ? 0 : get_time(city);
    const char* const name          = city.name.empty() ? "City" : city.name.c_str();
    ImGui::PushID(static_cast<int>(city.id));
    const bool is_pressed = touch_list_row(name, (selected_unit != nullptr) && (selected_unit->id == city.id));
    if (is_idle_city(tiles, city)) { // it stands out
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, ImGui::GetColorU32(ImVec4{warning_color.x, warning_color.y, warning_color.z, 0.18f}));
    }
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::floor(0.5f * (get_touch_row_height() - ImGui::GetTextLineHeight())));
    ImGui::TextUnformatted(name);
    for (int i = 1; i < shown_count; ++i) {
        switch (static_cast<Column>(c_touch_columns[static_cast<std::size_t>(i)].id)) {
            case Column::product: {
                if (is_idle) {
                    if (city.pause_turns_left > 0) {
                        touch_list_text(text_color, "Pause %d", city.pause_turns_left);
                    } else {
                        touch_list_text(warning_color, "Nothing");
                    }
                    break;
                }
                touch_list_cell(Tile_renderer::get_image_size(touch_image_scale).y);
                const ImVec2 start = ImGui::GetCursorPos();
                m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(city.player, city.production), touch_image_scale);
                ImGui::SameLine(0.0f, dp(8.0f));
                ImGui::SetCursorPosY(start.y + std::floor(0.5f * (Tile_renderer::get_image_size(touch_image_scale).y - ImGui::GetTextLineHeight())));
                ImGui::TextUnformatted(tiles.get_unit_type(city.production).name.c_str());
                break;
            }
            case Column::ready: {
                if (is_idle) {
                    touch_list_text(text_color, "%s", "-");
                } else if ((city.production_progress >= time) && (city.pause_turns_left == 0)) {
                    touch_list_text(warning_color, "waits for room");
                } else {
                    const int turns_left = get_production_turns_left(city);
                    touch_list_text(text_color, "%d turn%s", turns_left, (turns_left == 1) ? "" : "s");
                }
                break;
            }
            case Column::progress: {
                const float height = ImGui::GetFrameHeight() * 0.6f;
                touch_list_cell(height);
                if (!is_idle) {
                    std::array<char, 32> overlay;
                    *fmt::format_to_n(overlay.data(), overlay.size() - 1, "{} / {}", city.production_progress, time).out = '\0';
                    ImGui::PushStyleVarY(ImGuiStyleVar_FramePadding, 0.0f); // else the texts after it in the row move down to its baseline
                    ImGui::ProgressBar(static_cast<float>(city.production_progress) / static_cast<float>(time), ImVec2{-1.0f, height}, overlay.data());
                    ImGui::PopStyleVar();
                }
                break;
            }
            case Column::hit_points: touch_list_text(text_color, "%d / %d", city.hit_points, type.hit_points); break;
            case Column::size:       touch_list_text(text_color, "%d", type.city_size); break;
            case Column::fields:     touch_list_text(text_color, "%d / %d", get_field_count(city), max_city_field_count); break;
            case Column::place:      touch_list_text(text_color, "%d, %d", city.location.x, city.location.y); break;
            default: break;
        }
    }
    ImGui::PopID();
    if (is_pressed) {
        m_source->pick_unit(city.id);
        hide_window(); // it covers the map
    }
}

void Cities_window::touch_content_imgui(const Player_view& view)
{
    const Tiles& tiles      = *m_source->get_tiles();
    float        name_width = 0.0f;
    for (const Unit& unit : view.own_units) {
        if (is_city(tiles, unit)) {
            name_width = std::max(name_width, ImGui::CalcTextSize(unit.name.empty() ? "City" : unit.name.c_str()).x);
        }
    }
    const int count = begin_touch_list("cities", c_touch_columns, name_width);
    if (count == 0) {
        return;
    }
    m_list.update(view);
    for (const unit_id_t id : m_list.get_ids()) {
        const Unit* const city = view.find_own_unit(id);
        if (city != nullptr) {
            touch_city_row(*city, count);
        }
    }
    end_touch_list();
}

void Cities_window::content_imgui()
{
    const Player_view& view = *m_source->get_view();
    if (is_page()) {
        touch_content_imgui(view);
        return;
    }
    const ImGuiTableFlags table_flags = get_table_flags(
        ImGuiTableFlags_Sortable | ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable | ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg |
        ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit
    );
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{scaled(8.0f), scaled(2.0f)});
    if (!ImGui::BeginTable("cities", column_count, table_flags)) {
        ImGui::PopStyleVar();
        return;
    }
    const auto setup_column = [](const char* const name, const Column column) -> void {
        ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_None, 0.0f, static_cast<ImGuiID>(column));
    };
    ImGui::TableSetupScrollFreeze(1, 1);
    setup_column("City",     Column::city);
    setup_column("Player",   Column::owner);
    setup_column("Hex",      Column::place);
    setup_column("Size",     Column::size);
    setup_column("Fields",   Column::fields);
    setup_column("HP",       Column::hit_points);
    setup_column("Product",  Column::product);
    setup_column("Progress", Column::progress);
    setup_column("Ready in", Column::ready);
    ImGui::TableSetColumnEnabled(static_cast<int>(Column::owner), view.player == no_player); // a player sees only its own here
    table_headers_row();
    m_list.update(view);
    for (const unit_id_t id : m_list.get_ids()) {
        const Unit* const city = view.find_own_unit(id);
        if (city != nullptr) {
            city_row(view, *city);
        }
    }
    ImGui::EndTable();
    ImGui::PopStyleVar();
}

} // namespace hextiles
