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
#include "touch_icons.hpp"
#include "touch_layout.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

namespace power_deluxe {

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
    pause,
    progress,
    ready
};
constexpr int column_count = 10;

constexpr int   touch_image_scale = 3;
constexpr float choice_width      = 760.0f;


// What each makes and how far it is first; those that do not fit are left out
constexpr std::array<Touch_column, 8> c_touch_columns{{
    {static_cast<int>(Column::city),       "City",     ""},
    {static_cast<int>(Column::product),    "Makes",    "Air Transport WmWmWmWm"},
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
    on_change();
}

void Cities_window::on_change()
{
    m_list.on_change();
    const Player_view* const view = m_source->get_view();
    const Unit* const        city = (view != nullptr) ? view->find_own_unit(m_choice_city) : nullptr;
    if ((city == nullptr) || (m_control == nullptr)) {
        close_choice();
        return;
    }
    get_product_states(*view, *m_source->get_tiles(), *city, m_choices);
    if (!m_product_question.is_valid(*view)) {
        m_product_question.clear();
    }
}

auto Cities_window::window_flags() const -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs; // the keys are those of the map
}

auto Cities_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.page_list;
}

auto Cities_window::get_page_head() const -> Page_head
{
    return Page_head::table;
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
        case Column::pause:      return a.pause_turns_left - b.pause_turns_left;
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
    ImGui::TableNextColumn();
    pause_imgui(city);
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

void Cities_window::pause_imgui(const Unit& city)
{
    constexpr std::array<const char*, max_pause_turn_count + 1> labels{"No pause", "1 turn", "2 turns", "3 turns"};
    const int         pause = city.pause_turns_left;
    const char* const text  = (pause == 0) ? "-" : labels[static_cast<std::size_t>(pause)];
    if (m_control == nullptr) {
        ImGui::TextUnformatted(text);
        return;
    }
    ImGui::BeginDisabled(!m_control->is_own_turn());
    ImGui::SetNextItemWidth(get_combo_width(80.0f));
    if (ImGui::BeginCombo("##pause", text)) {
        for (int turns = 0; turns <= max_pause_turn_count; ++turns) {
            if (row_selectable(labels[static_cast<std::size_t>(turns)], turns == pause)) {
                m_control->pause_city(city.id, turns);
            }
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Pause");
    }
    ImGui::EndDisabled();
}

// The image and the name of the product, and a bed with the turns of a pause; as a button also an arrow
void Cities_window::touch_product_cell(const Unit& city)
{
    touch_list_cell(dp(48.0f));
    const bool    has_button = m_control != nullptr;
    const ImVec2  start      = ImGui::GetCursorScreenPos();
    Touch_place   place{Dp_rectangle{}};
    place.min = start;
    place.max = ImVec2{start.x + ImGui::GetContentRegionAvail().x, start.y + dp(48.0f)};
    const Button_look   look   = (has_button && !m_control->is_own_turn()) ? Button_look::disabled : Button_look::normal;
    const Button_colors colors = get_button_colors(look);
    if (has_button) {
        const bool is_pressed = region_button("##product", place, look, nullptr);
        if (erhe::imgui::is_item_recording()) {
            std::array<char, max_name_length + 16> label{};
            static_cast<void>(fmt::format_to_n(label.data(), label.size() - 1, "Product of {}", city.name));
            erhe::imgui::set_item_debug_label(label.data());
        }
        if (is_pressed) {
            open_choice(city);
        }
        const float arrow = dp(12.0f);
        draw_arrow(ImVec2{place.max.x - dp(6.0f) - (0.5f * arrow), place.get_center().y}, arrow, 180.0f, colors.symbol);
        place.max.x -= dp(12.0f) + arrow;
        place.min.x += dp(6.0f);
    }
    const Tiles& tiles     = *m_source->get_tiles();
    const bool   is_idle   = city.production == Unit_none;
    const int    pause     = city.pause_turns_left;
    ImFont* const icon_font = m_imgui_renderer.material_design_font();
    if (pause > 0) {
        const float width = dp(40.0f);
        Touch_place mark  = place;
        mark.min.x = std::max(place.min.x, place.max.x - width);
        if (icon_font != nullptr) {
            draw_icon(icon_font, ImVec2{mark.min.x + dp(12.0f), mark.get_center().y}, dp(20.0f), colors.symbol, touch_icons::c_bed);
        }
        mark.min.x += dp(26.0f);
        std::array<char, 8> turns{};
        static_cast<void>(fmt::format_to_n(turns.data(), turns.size() - 1, "{}", pause));
        fitted_text(mark, 16.0f, ImVec2{0.0f, 0.5f}, colors.text, turns.data());
        place.max.x -= width + dp(4.0f);
    }
    if (is_idle) {
        fitted_text(place, 16.0f, ImVec2{0.0f, 0.5f}, (pause > 0) ? colors.text : warning_color, (pause > 0) ? "Pause" : "Nothing");
        return;
    }
    const ImVec2 image_size = Tile_renderer::get_image_size(touch_image_scale);
    m_tile_renderer.draw_unit_tile(
        m_tile_renderer.get_single_unit_tile(city.player, city.production), glm::vec2{place.min.x + (0.5f * image_size.x), place.get_center().y}, image_size.y
    );
    place.min.x += image_size.x + dp(8.0f);
    fitted_text(place, 16.0f, ImVec2{0.0f, 0.5f}, colors.text, tiles.get_unit_type(city.production).name.c_str());
}

void Cities_window::open_choice(const Unit& city)
{
    m_choice_city  = city.id;
    m_opens_choice = true;
    m_product_question.clear();
    m_control->show_message(std::string{});
    get_product_states(*m_source->get_view(), *m_source->get_tiles(), city, m_choices);
}

void Cities_window::close_choice()
{
    m_choice_city  = no_unit_id;
    m_opens_choice = false;
    m_product_question.clear();
}

// What waits or was refused, else what the city makes; always two lines, so that no button moves under the finger
void Cities_window::choice_text_imgui(const Player_view& view, const Unit& city, const Touch_place& first, const Touch_place& second)
{
    const ImVec4&          text_color = ImGui::GetStyle().Colors[ImGuiCol_Text];
    std::array<char, 160>  text{};
    if (m_product_question.is_asked()) {
        static_cast<void>(fmt::format_to_n(text.data(), text.size() - 1, "{}. {}.", m_product_question.detail.data(), m_product_question.hint.data()));
        fitted_text(first,  16.0f, ImVec2{0.0f, 0.5f}, warning_color, m_product_question.title.data());
        fitted_text(second, 16.0f, ImVec2{0.0f, 0.5f}, text_color,    text.data());
        return;
    }
    const int pause = city.pause_turns_left;
    if (city.production == Unit_none) {
        fitted_text(first, 16.0f, ImVec2{0.0f, 0.5f}, (pause > 0) ? text_color : warning_color, "Makes nothing");
    } else {
        const int time = std::max(1, get_production_time(*m_source->get_tiles(), view.known_terrain.terrain, city, city.production, view.parameters.production_factor));
        static_cast<void>(fmt::format_to_n(
            text.data(), text.size() - 1, "Makes {}, {} of {} done", m_source->get_tiles()->get_unit_type(city.production).name, city.production_progress, time
        ));
        fitted_text(first, 16.0f, ImVec2{0.0f, 0.5f}, text_color, text.data());
    }
    if (!m_control->get_message().empty()) {
        fitted_text(second, 16.0f, ImVec2{0.0f, 0.5f}, warning_color, m_control->get_message().c_str());
    } else if (pause > 0) {
        text.fill('\0');
        static_cast<void>(fmt::format_to_n(text.data(), text.size() - 1, "Pauses for {} turn{}; the same button again ends the pause", pause, (pause == 1) ? "" : "s"));
        fitted_text(second, 16.0f, ImVec2{0.0f, 0.5f}, text_color, text.data());
    }
}

// None, the pauses and the products, as on the City tab
void Cities_window::choice_imgui(const Player_view& view)
{
    const Unit* const chosen = view.find_own_unit(m_choice_city);
    std::array<char, max_name_length + 32> title{};
    static_cast<void>(fmt::format_to_n(title.data(), title.size() - 1, "{}###choice", ((chosen == nullptr) || chosen->name.empty()) ? "City" : chosen->name.c_str()));
    if (m_opens_choice) {
        m_opens_choice = false;
        ImGui::OpenPopup(title.data());
    }
    if (!begin_question(title.data(), Question_place::middle, choice_width)) {
        m_choice_city = no_unit_id;
        return;
    }
    const Unit* const city = chosen;
    if ((city == nullptr) || (m_control == nullptr)) {
        ImGui::CloseCurrentPopup();
        end_question();
        return;
    }
    const float  line   = ImGui::GetTextLineHeight() + dp(2.0f);
    const float  width  = ImGui::GetContentRegionAvail().x;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    Touch_place  first{Dp_rectangle{}};
    first.min = origin;
    first.max = ImVec2{origin.x + width, origin.y + line};
    Touch_place  second = first;
    second.min.y += line;
    second.max.y += line;
    choice_text_imgui(view, *city, first, second);
    const ImVec2 grid{origin.x, second.max.y + dp(6.0f)};
    const int    count     = static_cast<int>(m_choices.size()) + max_pause_turn_count;
    const float  width_dp  = 100.0f * width / dp(100.0f); // dp() gives whole pixels
    ImFont* const icon_font = m_imgui_renderer.material_design_font();
    std::optional<Product_state> pressed_product;
    std::optional<int>           pressed_pause;
    for (int i = 0; i < count; ++i) {
        Touch_place cell{get_choice_place(width_dp, i)};
        cell.min = ImVec2{cell.min.x + grid.x, cell.min.y + grid.y};
        cell.max = ImVec2{cell.max.x + grid.x, cell.max.y + grid.y};
        if ((i >= 1) && (i <= max_pause_turn_count)) {
            if (pause_button(cell, *m_control, icon_font, *city, i)) {
                pressed_pause = i;
            }
            continue;
        }
        const Product_state& state = m_choices[static_cast<std::size_t>((i == 0) ? 0 : (i - max_pause_turn_count))];
        if (product_button(cell, *m_control, m_tile_renderer, icon_font, *city, state, m_product_question)) {
            pressed_product = state;
        }
    }
    ImGui::SetCursorScreenPos(ImVec2{grid.x, grid.y + dp(get_choice_height(width_dp, count) + 8.0f)});
    bool is_done = question_button("Cancel");
    // At the end, since an order can make the choices anew
    const unit_id_t city_id = city->id;
    if (pressed_product.has_value()) {
        const Product_tap tap = tap_product_of(*m_control, view, *city, pressed_product.value(), m_product_question);
        is_done = (tap == Product_tap::change) || (tap == Product_tap::current);
        if (tap == Product_tap::change) {
            m_control->set_production(city_id, pressed_product.value().type);
        }
    } else if (pressed_pause.has_value()) {
        if (m_control->is_own_turn()) {
            const int turns = pressed_pause.value();
            m_control->pause_city(city_id, (city->pause_turns_left == turns) ? 0 : turns);
            is_done = true;
        } else {
            m_product_question.clear();
            m_control->show_message("It is not your turn");
        }
    }
    if (is_done) {
        ImGui::CloseCurrentPopup();
    }
    end_question();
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
                touch_product_cell(city);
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
    const int count = begin_touch_list(*this, "cities", c_touch_columns, name_width);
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
    choice_imgui(view);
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
    setup_column("Pause",    Column::pause);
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

} // namespace power_deluxe
