#include "game/touch_panel.hpp"

#include "game/game.hpp"
#include "game/game_window.hpp"
#include "game/reports_window.hpp"
#include "game/selection_window.hpp"
#include "game/ui_style.hpp"
#include "tile_renderer.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

namespace hextiles {

namespace {

constexpr std::array<const char*, touch_tab_count>  c_tab_labels{"Unit", "City", "Reports", "Game"}; // in the order of Touch_tab
constexpr std::array<const char*, direction_count>  c_direction_labels{"North", "North East", "South East", "South", "South West", "North West"};

constexpr ImVec4 hex_color           {0.196f, 0.243f, 0.314f, 1.0f};
constexpr ImVec4 hex_border_color    {0.455f, 0.529f, 0.627f, 1.0f};
constexpr ImVec4 hex_disabled_color  {0.118f, 0.145f, 0.184f, 1.0f};
constexpr ImVec4 hex_disabled_border {0.263f, 0.314f, 0.384f, 1.0f};
constexpr ImVec4 arrow_disabled_color{0.400f, 0.459f, 0.541f, 1.0f};

[[nodiscard]] auto get_text_color() -> const ImVec4&
{
    return ImGui::GetStyle().Colors[ImGuiCol_Text];
}

// Flat above and below, as the hexes of the map
void draw_hex(const Touch_place& place, const ImVec4& fill, const ImVec4& border)
{
    const float  quarter = 0.25f * place.get_size().x;
    const float  middle  = place.get_center().y;
    const ImVec2 corners[6] = {
        {place.min.x + quarter, place.min.y}, {place.max.x - quarter, place.min.y}, {place.max.x, middle},
        {place.max.x - quarter, place.max.y}, {place.min.x + quarter, place.max.y}, {place.min.x, middle}
    };
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    draw_list->AddConvexPolyFilled(corners, 6, ImGui::GetColorU32(fill));
    draw_list->AddPolyline(corners, 6, ImGui::GetColorU32(border), dp(2.5f), ImDrawFlags_Closed);
}

[[nodiscard]] auto get_distance_squared(const ImVec2 a, const ImVec2 b) -> float
{
    return ((a.x - b.x) * (a.x - b.x)) + ((a.y - b.y) * (a.y - b.y));
}

}

auto c_str(const Touch_tab tab) -> const char*
{
    switch (tab) {
        case Touch_tab::unit:    return "unit";
        case Touch_tab::city:    return "city";
        case Touch_tab::reports: return "reports";
        case Touch_tab::game:    return "game";
        default:                 return "?";
    }
}

Touch_panel::Touch_panel(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Game_window&                 game_window,
    Reports_window&              reports_window,
    Selection_window&            selection_window,
    const Touch_ui&              touch_ui
)
    : Imgui_window      {imgui_renderer, imgui_windows, "Panel", "touch_panel"}
    , m_game            {game}
    , m_game_window     {game_window}
    , m_reports_window  {reports_window}
    , m_selection_window{selection_window}
    , m_touch_ui        {touch_ui}
{
    clear_initial_placement();
    hide_window();
}

auto Touch_panel::flags() -> ImGuiWindowFlags
{
    return get_touch_window_flags();
}

void Touch_panel::on_begin()
{
    place_next_window(m_touch_ui.get_layout().panel_window);
}

auto Touch_panel::has_close_button() const -> bool
{
    return false;
}

auto Touch_panel::is_available() const -> bool
{
    return m_touch_ui.get_page() == nullptr;
}

void Touch_panel::start()
{
    m_tab        = Touch_tab::unit;
    m_unit_info  = Unit_info::condition;
    m_shown_unit = no_unit_id;
    show_window();
}

void Touch_panel::show_tab(const Touch_tab tab)
{
    m_tab = tab;
}

void Touch_panel::show_selection()
{
    show_tab((m_selection_window.get_selected_city() != nullptr) ? Touch_tab::city : Touch_tab::unit);
}

void Touch_panel::on_change()
{
    const Unit* const unit    = m_game.get_view_source().get_selected_unit();
    const unit_id_t   unit_id = (unit != nullptr) ? unit->id : no_unit_id;
    if (unit_id == m_shown_unit) {
        return;
    }
    m_shown_unit = unit_id;
    m_unit_info  = Unit_info::condition;
    if ((m_tab == Touch_tab::unit) || (m_tab == Touch_tab::city)) {
        show_selection();
    }
}

auto Touch_panel::get_tab() const -> Touch_tab
{
    return m_tab;
}

auto Touch_panel::can_command_unit() const -> bool
{
    const Player_control& control = m_game.get_control();
    return m_game.is_commanding() && control.is_own_turn() && (control.get_selected_unit() != nullptr) && (m_selection_window.get_selected_city() == nullptr);
}

void Touch_panel::imgui()
{
    const Touch_layout& layout = m_touch_ui.get_layout();
    tabs_imgui(layout);
    switch (m_tab) {
        case Touch_tab::unit: {
            unit_info_imgui (layout.info);
            next_unit_imgui (layout);
            directions_imgui(layout);
            commands_imgui  (layout);
            break;
        }
        case Touch_tab::city: {
            city_info_imgui(layout.info);
            next_unit_imgui(layout);
            products_imgui (layout.products);
            break;
        }
        case Touch_tab::reports: {
            reports_imgui(layout.list);
            break;
        }
        case Touch_tab::game: {
            game_imgui(layout.list);
            break;
        }
    }
    end_turn_imgui(layout.end_turn);
    m_selection_window.questions_imgui();
    m_game_window     .questions_imgui();
}

void Touch_panel::tabs_imgui(const Touch_layout& layout)
{
    for (std::size_t i = 0; i < touch_tab_count; ++i) {
        const Touch_tab tab = static_cast<Touch_tab>(i);
        if (region_button(c_tab_labels[i], layout.tabs[i], (tab == m_tab) ? Button_look::selected : Button_look::normal, c_tab_labels[i])) {
            show_tab(tab);
        }
    }
}

void Touch_panel::state_imgui()
{
    const Player_control& control = m_game.get_control();
    if (!control.get_message().empty()) {
        ImGui::TextColored(warning_color, "%s", control.get_message().c_str());
    }
    const int waiting_count = control.get_waiting_count();
    if (control.is_own_turn() && (waiting_count > 0)) {
        ImGui::TextDisabled("%d unit%s can still act", waiting_count, (waiting_count == 1) ? "" : "s");
    }
}

void Touch_panel::unit_info_imgui(const Dp_rectangle& region)
{
    if (begin_region("##unit_info", region)) {
        state_imgui();
        switch (m_unit_info) {
            case Unit_info::load: m_selection_window.load_orders_imgui(); break;
            case Unit_info::more: m_selection_window.more_orders_imgui(); break;
            default:              m_selection_window.unit_info_imgui();   break;
        }
    }
    end_region();
}

// The same as Previous Unit and Next Unit of the Game window
void Touch_panel::next_unit_imgui(const Touch_layout& layout)
{
    const auto button = [this](const char* const label, const Dp_rectangle& region, const float arrow_degrees, const Search_direction direction) -> void {
        if (region_button(label, region, Button_look::normal, nullptr)) {
            m_game.show_now();
            m_game.get_control().select_next(direction);
        }
        Dp_rectangle upper = region;
        Dp_rectangle lower = region;
        upper.size.y     = 0.6f * region.size.y;
        lower.position.y = region.position.y + upper.size.y;
        lower.size.y     = (0.4f * region.size.y) - 4.0f;
        draw_arrow(Touch_place{upper}.get_center(), dp(20.0f), arrow_degrees, get_text_color());
        fitted_text(Touch_place{lower}, 14.0f, ImVec2{0.5f, 0.5f}, get_text_color(), label);
    };
    ImGui::BeginDisabled(!m_game.get_control().is_own_turn());
    button("Prev", layout.previous, -90.0f, Search_direction::previous);
    button("Next", layout.next,      90.0f, Search_direction::next);
    ImGui::EndDisabled();
}

// The rectangles of the hexes overlap, and ImGui gives the pointer to the first item under it: that is the hex with the nearest center
void Touch_panel::directions_imgui(const Touch_layout& layout)
{
    constexpr int count   = direction_count + 1; // the last one is Skip
    const ImVec2  pointer = ImGui::GetIO().MousePos;
    const auto get_region = [&layout](const int i) -> const Dp_rectangle& {
        return (i == direction_count) ? layout.skip : layout.direction_buttons[static_cast<std::size_t>(i)];
    };
    int   nearest          = 0;
    float nearest_distance = get_distance_squared(pointer, Touch_place{get_region(0)}.get_center());
    for (int i = 1; i < count; ++i) {
        const float distance = get_distance_squared(pointer, Touch_place{get_region(i)}.get_center());
        if (distance < nearest_distance) {
            nearest          = i;
            nearest_distance = distance;
        }
    }
    ImGui::BeginDisabled(!can_command_unit());
    for (int i = 0; i < count; ++i) {
        const int button = (nearest + i) % count;
        if (button == direction_count) {
            skip_button(get_region(button));
        } else {
            direction_button(get_region(button), static_cast<direction_t>(button));
        }
    }
    ImGui::EndDisabled();
}

void Touch_panel::direction_button(const Dp_rectangle& region, const direction_t direction)
{
    const Touch_place place     {region};
    const bool        is_enabled{can_command_unit()};
    ImGui::SetCursorScreenPos(place.min);
    if (ImGui::InvisibleButton(c_direction_labels[static_cast<std::size_t>(direction)], place.get_size())) {
        m_game.move_by_player(direction);
    }
    const ImVec4& fill = ImGui::IsItemActive() ? ImGui::GetStyle().Colors[ImGuiCol_ButtonActive] : (is_enabled ? hex_color : hex_disabled_color);
    draw_hex(place, fill, is_enabled ? hex_border_color : hex_disabled_border);
    draw_arrow(place.get_center(), 0.36f * place.get_size().y, 60.0f * static_cast<float>(direction), is_enabled ? get_text_color() : arrow_disabled_color);
}

void Touch_panel::skip_button(const Dp_rectangle& region)
{
    const Touch_place place{region};
    ImGui::SetCursorScreenPos(place.min);
    if (ImGui::InvisibleButton("Skip", place.get_size())) {
        m_game.get_control().skip_selected();
    }
    if (!can_command_unit()) {
        return; // as in the draft: nothing is drawn in the middle
    }
    draw_hex(place, ImGui::IsItemActive() ? ImGui::GetStyle().Colors[ImGuiCol_ButtonActive] : hex_color, hex_border_color);
    fitted_text(place, 16.0f, ImVec2{0.5f, 0.5f}, get_text_color(), "Skip");
}

void Touch_panel::toggle_info(const Unit_info info)
{
    m_unit_info = (m_unit_info == info) ? Unit_info::condition : info;
}

void Touch_panel::commands_imgui(const Touch_layout& layout)
{
    Player_control&   control       = m_game.get_control();
    const bool        can_command   = can_command_unit();
    const Unit* const unit          = control.get_selected_unit();
    const bool        is_on_sentry  = (unit != nullptr) && control.get_orders().is_on_sentry(unit->id);
    const bool        has_load      = m_selection_window.has_load_options();
    const auto get_look = [this](const Unit_info info) -> Button_look { return (m_unit_info == info) ? Button_look::selected : Button_look::normal; };

    ImGui::BeginDisabled(!can_command);
    if (region_button("Sentry", layout.commands[0], Button_look::normal, is_on_sentry ? "Wake Up" : "Sentry")) {
        control.toggle_sentry_selected();
    }
    ImGui::BeginDisabled(true); // needs an order that waits for its target: step U2 of doc/plans/hextiles_android.md
    static_cast<void>(region_button("Go To", layout.commands[1], Button_look::normal, "Go To"));
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!has_load && (m_unit_info != Unit_info::load));
    if (region_button("Load", layout.commands[2], get_look(Unit_info::load), "Load")) {
        toggle_info(Unit_info::load);
    }
    ImGui::EndDisabled();
    if (region_button("More", layout.commands[3], get_look(Unit_info::more), "More")) {
        toggle_info(Unit_info::more);
    }
    ImGui::EndDisabled();
}

void Touch_panel::city_info_imgui(const Dp_rectangle& region)
{
    if (begin_region("##city_info", region)) {
        const Player_control& control = m_game.get_control();
        if (!control.get_message().empty()) {
            ImGui::TextColored(warning_color, "%s", control.get_message().c_str());
        }
        m_selection_window.city_info_imgui();
    }
    end_region();
}

void Touch_panel::products_imgui(const Dp_rectangle& region)
{
    if (begin_region("##products", region)) {
        m_selection_window.products_imgui();
    }
    end_region();
}

void Touch_panel::reports_imgui(const Dp_rectangle& region)
{
    if (begin_region("##reports_tab", region)) {
        m_reports_window.imgui();
    }
    end_region();
}

void Touch_panel::game_imgui(const Dp_rectangle& region)
{
    if (begin_region("##game_tab", region)) {
        m_game_window.game_tab_imgui();
    }
    end_region();
}

// The state of the turn is the text of the button
void Touch_panel::end_turn_imgui(const Dp_rectangle& region)
{
    const Player_control&    control = m_game.get_control();
    const Player_view* const view    = control.get_view();
    std::array<char, 96>     text;
    if (control.is_own_turn()) {
        *fmt::format_to_n(text.data(), text.size() - 1, "End Turn").out = '\0';
    } else if ((view == nullptr) || !control.is_connected() || (view->winner != no_player)) {
        *fmt::format_to_n(text.data(), text.size() - 1, "The game is over").out = '\0';
    } else {
        *fmt::format_to_n(text.data(), text.size() - 1, "Waiting for {}", view->players[static_cast<std::size_t>(view->current_player)].name).out = '\0';
    }
    ImGui::BeginDisabled(!control.is_own_turn());
    if (region_button("End Turn", region, control.is_own_turn() ? Button_look::go : Button_look::normal, text.data())) {
        m_game_window.end_turn();
    }
    ImGui::EndDisabled();
}

Touch_bar::Touch_bar(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Game&                        game,
    Tile_renderer&               tile_renderer,
    Touch_panel&                 panel,
    Touch_ui&                    touch_ui,
    erhe::imgui::Imgui_window&   menu
)
    : Imgui_window   {imgui_renderer, imgui_windows, "Bar", "touch_bar"}
    , m_game         {game}
    , m_tile_renderer{tile_renderer}
    , m_panel        {panel}
    , m_touch_ui     {touch_ui}
    , m_menu         {menu}
{
    clear_initial_placement();
    set_min_size(1.0f, 1.0f);
    hide_window();
}

auto Touch_bar::flags() -> ImGuiWindowFlags
{
    return get_touch_window_flags();
}

void Touch_bar::on_begin()
{
    place_next_window(m_touch_ui.get_layout().bar_window);
}

auto Touch_bar::has_close_button() const -> bool
{
    return false;
}

auto Touch_bar::is_available() const -> bool
{
    return m_touch_ui.get_page() == nullptr;
}

void Touch_bar::imgui()
{
    const Touch_layout&      layout = m_touch_ui.get_layout();
    const Player_view* const view   = m_game.get_view_source().get_view();
    menu_imgui(layout.menu_button);
    if (view != nullptr) {
        turn_imgui(layout.turn, *view);
        news_imgui(layout);
    }
}

void Touch_bar::menu_imgui(const Dp_rectangle& region)
{
    if (region_button("Menu", region, Button_look::flat, nullptr)) {
        m_menu.show_window();
    }
    const Touch_place place {region};
    const ImVec2      center = place.get_center();
    const float       half_width  = dp(11.0f);
    const float       half_height = dp(1.5f);
    for (const float offset : {-7.0f, 0.0f, 7.0f}) {
        const float y = center.y + dp(offset);
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{center.x - half_width, y - half_height}, ImVec2{center.x + half_width, y + half_height}, ImGui::GetColorU32(get_text_color()));
    }
}

void Touch_bar::turn_imgui(const Dp_rectangle& region, const Player_view& view)
{
    std::array<char, 48> turn;
    std::array<char, 96> name;
    std::array<char, 48> technology;
    const int            max_turn_count = view.parameters.max_turn_count;
    const int            player         = (view.player != no_player) ? view.player : view.current_player;
    if (max_turn_count > 0) {
        *fmt::format_to_n(turn.data(), turn.size() - 1, "Turn {} of {}", view.turn, max_turn_count).out = '\0';
    } else {
        *fmt::format_to_n(turn.data(), turn.size() - 1, "Turn {}", view.turn).out = '\0';
    }
    *fmt::format_to_n(name.data(), name.size() - 1, "{}", (player != no_player) ? view.players[static_cast<std::size_t>(player)].name.c_str() : "").out = '\0';
    *fmt::format_to_n(technology.data(), technology.size() - 1, "Technology {}", view.technology).out = '\0';

    // Three texts and the square of the player, smaller together when they do not fit
    const Touch_place place {region};
    ImFont* const     font        = ImGui::GetFont();
    const float       wanted_size = ImGui::GetFontSize();
    const float       square      = 0.8f * wanted_size;
    const float       gap         = dp(8.0f);
    const auto get_width = [font](const float font_size, const char* const text) -> float { return font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, text).x; };
    const float  text_width = square + get_width(wanted_size, turn.data()) + get_width(wanted_size, name.data()) + get_width(wanted_size, technology.data());
    const float  scale      = std::min({1.0f, std::max(1.0f, place.get_size().x - (3.0f * gap)) / text_width, place.get_size().y / wanted_size});
    const float  font_size  = std::max(1.0f, std::floor(scale * wanted_size));
    const glm::vec4 rgba    = m_tile_renderer.get_player_color(player);
    const ImVec4 color      {rgba.x, rgba.y, rgba.z, 1.0f};
    ImDrawList*  draw_list  = ImGui::GetWindowDrawList();
    const float  y          = std::round(place.get_center().y - (0.5f * font_size));
    float        x          = place.min.x;
    draw_list->AddText(font, font_size, ImVec2{x, y}, ImGui::GetColorU32(get_text_color()), turn.data());
    x += get_width(font_size, turn.data()) + gap;
    const float half_square = 0.5f * scale * square;
    draw_list->AddRectFilled(ImVec2{x, place.get_center().y - half_square}, ImVec2{x + (2.0f * half_square), place.get_center().y + half_square}, ImGui::GetColorU32(color));
    x += (2.0f * half_square) + gap;
    draw_list->AddText(font, font_size, ImVec2{x, y}, ImGui::GetColorU32(color), name.data());
    x += get_width(font_size, name.data()) + gap;
    draw_list->AddText(font, font_size, ImVec2{x, y}, ImGui::GetColorU32(ImGuiCol_TextDisabled), technology.data());
}

void Touch_bar::news_imgui(const Touch_layout& layout)
{
    const Report_log&             log       = m_game.get_view_source().get_reports();
    const std::span<const Report> reports   = log.get_reports();
    const int                     new_count = log.get_new_count();
    const Turn_recap&             recap     = m_game.get_recap();
    const char*                   text      = nullptr;
    if (recap.is_holding()) {
        text = "The computer plays: you see its moves when your turn starts";
    } else if (recap.is_open()) {
        text = "Looking back";
    } else if (new_count > 0) {
        for (std::size_t i = reports.size(); i > 0; --i) {
            if (reports[i - 1].is_new) {
                text = reports[i - 1].text.c_str();
                break;
            }
        }
    }
    if ((text != nullptr) && (layout.news.size.x > 0.0f)) {
        const Touch_place place{layout.news};
        if (region_button("News", layout.news, Button_look::flat, nullptr)) {
            m_panel.show_tab(Touch_tab::reports);
        }
        const ImVec2 size = ImGui::CalcTextSize(text);
        const ImVec2 min{place.min.x, std::round(place.get_center().y - (0.5f * size.y))};
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), min, place.max, place.max.x, text, nullptr, &size);
    }
    if (new_count > 0) {
        std::array<char, 16> count;
        *fmt::format_to_n(count.data(), count.size() - 1, "{} new", new_count).out = '\0';
        ImGui::PushStyleColor(ImGuiCol_Text, new_color);
        if (region_button("New Reports", layout.news_button, Button_look::flat, count.data())) {
            m_panel.show_tab(Touch_tab::reports);
        }
        ImGui::PopStyleColor();
    }
}

} // namespace hextiles
