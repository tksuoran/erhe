#include "game/units_window.hpp"

#include "game/ui_style.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "touch_layout.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace power_deluxe {

namespace {

constexpr int image_scale = 2;

enum class Column : int {
    unit = 0,
    owner,
    place,
    hit_points,
    moves,
    fuel,
    ammunition,
    experience,
    attack,
    defense,
    range,
    vision,
    state
};

class Column_info
{
public:
    Column      column;
    const char* name;
    const char* tooltip;
};

constexpr std::array<Column_info, 13> c_columns{{
    {Column::unit,       "Unit",       "A click on a name goes to the unit"},
    {Column::owner,      "Player",     "Whose unit it is"},
    {Column::place,      "Hex",        "Where it is"},
    {Column::hit_points, "HP",         "Hit points, of the most that the type has"},
    {Column::moves,      "Moves",      "Move points left in this turn, of those of the type"},
    {Column::fuel,       "Fuel",       "Of the tank; empty for types that need none"},
    {Column::ammunition, "Ammo",       "Shots left for ranged attacks; empty for types that cannot fire"},
    {Column::experience, "Exp",        "Experience"},
    {Column::attack,     "Attack",     "Against air / ground / sea / underwater"},
    {Column::defense,    "Defense",    "Against air / ground / sea / underwater"},
    {Column::range,      "Range",      "Of ranged attacks, in hexes"},
    {Column::vision,     "Vision",     "How far it sees, in hexes"},
    {Column::state,      "State",      "Its order, or that it is carried"}
}};

constexpr int touch_image_scale = 3;

// The most useful ones first; those that do not fit are left out
constexpr std::array<Touch_column, 12> c_touch_columns{{
    {static_cast<int>(Column::unit),       "Unit",    ""},
    {static_cast<int>(Column::hit_points), "HP",      "88 / 88"},
    {static_cast<int>(Column::moves),      "Moves",   "88 / 88"},
    {static_cast<int>(Column::state),      "State",   "building"},
    {static_cast<int>(Column::place),      "Hex",     "188, 88"},
    {static_cast<int>(Column::fuel),       "Fuel",    "88 / 88"},
    {static_cast<int>(Column::ammunition), "Ammo",    "88 / 88"},
    {static_cast<int>(Column::experience), "Exp",     "188"},
    {static_cast<int>(Column::attack),     "Attack",  "88 / 88 / 88 / 88"},
    {static_cast<int>(Column::defense),    "Defense", "88 / 88 / 88 / 88"},
    {static_cast<int>(Column::range),      "Range",   "88"},
    {static_cast<int>(Column::vision),     "Vision",  "88"}
}};

// Sorted by the share that is left, so that the worst ones are together
[[nodiscard]] auto compare_shares(const int a, const int a_full, const int b, const int b_full) -> int
{
    const int64_t left  = static_cast<int64_t>(a) * std::max(1, b_full);
    const int64_t right = static_cast<int64_t>(b) * std::max(1, a_full);
    return (left < right) ? -1 : ((left > right) ? 1 : 0);
}

[[nodiscard]] auto get_sum(const int (&values)[4]) -> int
{
    return values[0] + values[1] + values[2] + values[3];
}

void share_cell(const int value, const int full)
{
    ImGui::TableNextColumn();
    if (full > 0) {
        const bool is_low = (4 * value) < full;
        ImGui::TextColored(is_low ? bad_color : ImGui::GetStyle().Colors[ImGuiCol_Text], "%d / %d", value, full);
    }
}

void battle_cell(const int (&values)[4])
{
    ImGui::TableNextColumn();
    ImGui::Text("%d / %d / %d / %d", values[0], values[1], values[2], values[3]);
}

}

Units_window::Units_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Player_control&              control,
    Tile_renderer&               tile_renderer
)
    : Page_window   {imgui_renderer, imgui_windows, "Units", "units"}
    , m_source       {&control}
    , m_control      {&control}
    , m_tile_renderer{tile_renderer}
    , m_list         {
        [this](const Unit& unit) -> bool { return !is_city(*m_source->get_tiles(), unit); },
        [this](const Unit& a, const Unit& b, const int column) -> int { return compare(a, b, column); }
    }
{
    set_initial_placement("", 0.5f, 0.4f);
    hide_window();
}

void Units_window::set_source(Map_view_source& source, const Player_control* const control)
{
    m_source  = &source;
    m_control = control;
    m_list.on_change();
}

void Units_window::on_change()
{
    m_list.on_change();
}

auto Units_window::window_flags() const -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs; // the keys are those of the map
}

auto Units_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.page_list;
}

auto Units_window::get_page_head() const -> Page_head
{
    return Page_head::table;
}

auto Units_window::has_content() const -> bool
{
    return m_source->get_view() != nullptr;
}

auto Units_window::compare(const Unit& a, const Unit& b, const int column) const -> int
{
    const Tiles&      tiles  = *m_source->get_tiles();
    const Unit_type&  a_type = tiles.get_unit_type(a.type);
    const Unit_type&  b_type = tiles.get_unit_type(b.type);
    const Mode_values a_mode = get_mode_values(tiles, a);
    const Mode_values b_mode = get_mode_values(tiles, b);
    switch (static_cast<Column>(column)) {
        case Column::unit:       return a_type.name.compare(b_type.name);
        case Column::owner:      return a.player - b.player;
        case Column::place:      return (a.location.x != b.location.x) ? (a.location.x - b.location.x) : (a.location.y - b.location.y);
        case Column::hit_points: return compare_shares(a.hit_points, a_type.hit_points, b.hit_points, b_type.hit_points);
        case Column::moves:      return a.move_points - b.move_points;
        case Column::fuel:       return compare_shares(a.fuel, a_type.fuel, b.fuel, b_type.fuel);
        case Column::ammunition: return compare_shares(a.ammunition, a_type.ranged_attack_ammo, b.ammunition, b_type.ranged_attack_ammo);
        case Column::experience: return a.experience - b.experience;
        case Column::attack:     return get_sum(a_type.attack) - get_sum(b_type.attack);
        case Column::defense:    return get_sum(a_type.defense) - get_sum(b_type.defense);
        case Column::range:      return a_mode.range - b_mode.range;
        case Column::vision:     return a_mode.vision_range - b_mode.vision_range;
        case Column::state:      return std::string_view{get_state(a)}.compare(get_state(b));
        default:                 return 0;
    }
}

auto Units_window::get_state(const Unit& unit) const -> const char*
{
    if (unit.carrier != no_unit_id) {
        return "carried";
    }
    if (unit.building != Building::none) {
        return "building";
    }
    if (m_control != nullptr) {
        const Unit_orders& orders = m_control->get_orders();
        if (orders.is_on_sentry(unit.id)) {
            return "sentry";
        }
        if (orders.get_move_to(unit.id).has_value()) {
            return "moving";
        }
        if (orders.is_skipped(unit.id)) {
            return "skip";
        }
    }
    return (unit.mode == Unit_mode::low) ? "hidden" : "";
}

void Units_window::unit_row(const Player_view& view, const Unit& unit)
{
    const Tiles&      tiles = *m_source->get_tiles();
    const Unit_type&  type  = tiles.get_unit_type(unit.type);
    const Mode_values mode  = get_mode_values(tiles, unit);
    const Unit* const selected_unit = m_source->get_selected_unit();
    ImGui::PushID(static_cast<int>(unit.id));
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    begin_row_image(Tile_renderer::get_image_size(image_scale).y);
    m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(tiles, unit.player, unit.type, unit.mode), image_scale);
    end_row_image();
    if (row_selectable(type.name.c_str(), (selected_unit != nullptr) && (selected_unit->id == unit.id), ImGuiSelectableFlags_SpanAllColumns)) {
        m_source->pick_unit(unit.id);
    }
    if (ImGui::TableNextColumn()) {
        align_text_to_row();
        ImGui::TextUnformatted(view.players[static_cast<std::size_t>(unit.player)].name.c_str());
    }
    ImGui::TableNextColumn();
    align_text_to_row(); // and the columns after it
    ImGui::Text("%d, %d", unit.location.x, unit.location.y);
    share_cell(unit.hit_points, type.hit_points);
    ImGui::TableNextColumn();
    ImGui::Text("%d / %d", unit.move_points, mode.move_points);
    share_cell(unit.fuel, type.fuel);
    share_cell(unit.ammunition, type.ranged_attack_ammo);
    ImGui::TableNextColumn();
    ImGui::Text("%d", unit.experience);
    battle_cell(type.attack);
    battle_cell(type.defense);
    ImGui::TableNextColumn();
    if (type.ranged_attack_ammo > 0) {
        ImGui::Text("%d", mode.range);
    }
    ImGui::TableNextColumn();
    ImGui::Text("%d", mode.vision_range);
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(get_state(unit));
    ImGui::PopID();
}

void Units_window::touch_unit_row(const Unit& unit, const int column_count)
{
    const Tiles&      tiles         = *m_source->get_tiles();
    const Unit_type&  type          = tiles.get_unit_type(unit.type);
    const Mode_values mode          = get_mode_values(tiles, unit);
    const Unit* const selected_unit = m_source->get_selected_unit();
    const ImVec4&     text_color    = ImGui::GetStyle().Colors[ImGuiCol_Text];
    const auto share_text = [&text_color](const int value, const int full) -> void {
        if (full > 0) {
            touch_list_text(((4 * value) < full) ? bad_color : text_color, "%d / %d", value, full);
        } else {
            touch_list_text(text_color, "%s", "");
        }
    };
    std::array<char, 80> label{};
    if (erhe::imgui::is_item_recording()) { // units of one type differ by their places
        static_cast<void>(fmt::format_to_n(label.data(), label.size() - 1, "{} at {}, {}", type.name, unit.location.x, unit.location.y));
    }
    ImGui::PushID(static_cast<int>(unit.id));
    const bool   is_pressed = touch_list_row(label.data(), (selected_unit != nullptr) && (selected_unit->id == unit.id));
    const ImVec2 image_size = Tile_renderer::get_image_size(touch_image_scale);
    const ImVec2 start      = ImGui::GetCursorPos();
    ImGui::SetCursorPosY(start.y + std::floor(0.5f * (get_touch_row_height() - image_size.y)));
    m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(tiles, unit.player, unit.type, unit.mode), touch_image_scale);
    ImGui::SameLine(0.0f, dp(8.0f));
    ImGui::SetCursorPosY(start.y + std::floor(0.5f * (get_touch_row_height() - ImGui::GetTextLineHeight())));
    ImGui::TextUnformatted(type.name.c_str());
    for (int i = 1; i < column_count; ++i) {
        switch (static_cast<Column>(c_touch_columns[static_cast<std::size_t>(i)].id)) {
            case Column::hit_points: share_text(unit.hit_points, type.hit_points); break;
            case Column::moves:      touch_list_text(text_color, "%d / %d", unit.move_points, mode.move_points); break;
            case Column::state:      touch_list_text(text_color, "%s", get_state(unit)); break;
            case Column::place:      touch_list_text(text_color, "%d, %d", unit.location.x, unit.location.y); break;
            case Column::fuel:       share_text(unit.fuel, type.fuel); break;
            case Column::ammunition: share_text(unit.ammunition, type.ranged_attack_ammo); break;
            case Column::experience: touch_list_text(text_color, "%d", unit.experience); break;
            case Column::attack:     touch_list_text(text_color, "%d / %d / %d / %d", type.attack[0], type.attack[1], type.attack[2], type.attack[3]); break;
            case Column::defense:    touch_list_text(text_color, "%d / %d / %d / %d", type.defense[0], type.defense[1], type.defense[2], type.defense[3]); break;
            case Column::vision:     touch_list_text(text_color, "%d", mode.vision_range); break;
            case Column::range: {
                if (type.ranged_attack_ammo > 0) {
                    touch_list_text(text_color, "%d", mode.range);
                } else {
                    touch_list_text(text_color, "%s", "");
                }
                break;
            }
            default: break;
        }
    }
    ImGui::PopID();
    if (is_pressed) {
        m_source->pick_unit(unit.id);
        hide_window(); // it covers the map
    }
}

void Units_window::touch_content_imgui(const Player_view& view)
{
    const Tiles& tiles      = *m_source->get_tiles();
    float        name_width = 0.0f;
    for (const Unit& unit : view.own_units) {
        if (!is_city(tiles, unit)) {
            name_width = std::max(name_width, ImGui::CalcTextSize(tiles.get_unit_type(unit.type).name.c_str()).x);
        }
    }
    const int column_count = begin_touch_list(*this, "units", c_touch_columns, Tile_renderer::get_image_size(touch_image_scale).x + dp(8.0f) + name_width);
    if (column_count == 0) {
        return;
    }
    m_list.update(view);
    for (const unit_id_t id : m_list.get_ids()) {
        const Unit* const unit = view.find_own_unit(id);
        if (unit != nullptr) {
            touch_unit_row(*unit, column_count);
        }
    }
    end_touch_list();
}

void Units_window::content_imgui()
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
    if (!ImGui::BeginTable("units", static_cast<int>(c_columns.size()), table_flags)) {
        ImGui::PopStyleVar();
        return;
    }
    ImGui::TableSetupScrollFreeze(1, 1);
    for (const Column_info& info : c_columns) {
        ImGui::TableSetupColumn(info.name, ImGuiTableColumnFlags_None, 0.0f, static_cast<ImGuiID>(info.column));
    }
    ImGui::TableSetColumnEnabled(static_cast<int>(Column::owner), view.player == no_player); // a player sees only its own here
    next_header_row(get_touch_item_size());
    for (const Column_info& info : c_columns) {
        if (ImGui::TableSetColumnIndex(static_cast<int>(info.column))) {
            ImGui::TableHeader(info.name);
            ImGui::SetItemTooltip("%s", info.tooltip);
        }
    }
    m_list.update(view);
    for (const unit_id_t id : m_list.get_ids()) {
        const Unit* const unit = view.find_own_unit(id);
        if (unit != nullptr) {
            unit_row(view, *unit);
        }
    }
    ImGui::EndTable();
    ImGui::PopStyleVar();
}

} // namespace power_deluxe
