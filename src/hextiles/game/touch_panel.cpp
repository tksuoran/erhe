#include "game/touch_panel.hpp"

#include "game/game.hpp"
#include "game/game_window.hpp"
#include "game/reports_window.hpp"
#include "game/selection_window.hpp"
#include "game/ui_style.hpp"
#include "building.hpp"
#include "combat.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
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
#include <string>
#include <utility>

namespace hextiles {

namespace {

constexpr std::array<const char*, touch_tab_count>  c_tab_labels{"Unit", "City", "Reports", "Game"}; // in the order of Touch_tab
constexpr std::array<const char*, direction_count>  c_direction_labels{"North", "North East", "South East", "South", "South West", "North West"};

class Hex_colors
{
public:
    ImVec4 fill;
    ImVec4 border;
};

constexpr Hex_colors skip_colors   {{0.196f, 0.243f, 0.314f, 1.0f}, {0.455f, 0.529f, 0.627f, 1.0f}};
constexpr Hex_colors blocked_colors{{0.118f, 0.145f, 0.184f, 1.0f}, {0.263f, 0.314f, 0.384f, 1.0f}};
constexpr Hex_colors move_colors   {{0.184f, 0.490f, 0.235f, 1.0f}, {0.557f, 0.988f, 0.620f, 1.0f}};
constexpr Hex_colors attack_colors {{0.710f, 0.169f, 0.149f, 1.0f}, {0.965f, 0.561f, 0.529f, 1.0f}};
constexpr Hex_colors waiting_colors{{1.000f, 0.290f, 0.251f, 1.0f}, {1.000f, 1.000f, 1.000f, 1.0f}};
constexpr ImVec4     arrow_disabled_color{0.400f, 0.459f, 0.541f, 1.0f};
constexpr ImVec4     notice_color        {0.059f, 0.075f, 0.098f, 1.0f};

// What an armed order waits for
[[nodiscard]] auto get_target_text(const Order_mode mode) -> const char*
{
    switch (mode) {
        case Order_mode::go_to:    return "Go To: tap the hex to go to";
        case Order_mode::fire:     return "Fire At: tap a hex with a violet dot";
        case Order_mode::demolish: return "Demolish: tap a hex with a violet dot";
        case Order_mode::unload:   return "Unload: tap a green hex, or its arrow";
        default:                   return "";
    }
}

[[nodiscard]] auto get_second_tap_text(const Order_mode mode) -> const char*
{
    switch (mode) {
        case Order_mode::attack:   return "Tap the arrow again to attack";
        case Order_mode::go_to:    return "Tap the hex again to go";
        case Order_mode::fire:     return "Tap the hex again to fire";
        case Order_mode::demolish: return "Tap the hex again to demolish";
        case Order_mode::unload:   return "Tap the hex again to unload";
        default:                   return "";
    }
}

[[nodiscard]] auto get_text_color() -> const ImVec4&
{
    return ImGui::GetStyle().Colors[ImGuiCol_Text];
}

// Flat above and below, as the hexes of the map
void draw_hex(const Touch_place& place, const Hex_colors& colors)
{
    const float  quarter = 0.25f * place.get_size().x;
    const float  middle  = place.get_center().y;
    const ImVec2 corners[6] = {
        {place.min.x + quarter, place.min.y}, {place.max.x - quarter, place.min.y}, {place.max.x, middle},
        {place.max.x - quarter, place.max.y}, {place.min.x + quarter, place.max.y}, {place.min.x, middle}
    };
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    draw_list->AddConvexPolyFilled(corners, 6, ImGui::GetColorU32(colors.fill));
    draw_list->AddPolyline(corners, 6, ImGui::GetColorU32(colors.border), dp(2.5f), ImDrawFlags_Closed);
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
    update_orders();
    show_window();
}

void Touch_panel::show_tab(const Touch_tab tab)
{
    if (tab != m_tab) {
        m_tab = tab;
        m_game.get_control().cancel_aim();
    }
}

void Touch_panel::show_selection()
{
    show_tab((m_selection_window.get_selected_city() != nullptr) ? Touch_tab::city : Touch_tab::unit);
}

void Touch_panel::on_change()
{
    update_orders();
    const Order_mode mode = m_game.get_control().get_aim().mode;
    if ((mode != Order_mode::none) && (mode != Order_mode::attack)) {
        m_unit_info = Unit_info::condition; // More has armed it
    }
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

void Touch_panel::update_orders()
{
    m_directions.fill(Direction_state{});
    m_third_order  = Order_mode::none;
    m_go_to_result = Command_result::not_current_player;
    m_third_result = Command_result::not_current_player;
    Player_control&   control = m_game.get_control();
    const Unit* const unit    = control.get_selected_unit();
    if (!m_game.is_commanding() || (unit == nullptr)) {
        return;
    }
    const Tiles&     tiles     = *control.get_tiles();
    const Unit_type& unit_type = tiles.get_unit_type(unit->type);
    m_third_order =
        (unit->carrier != no_unit_id)                ? Order_mode::unload   :
        (unit_type.cargo_space > 0)                  ? Order_mode::none     :
        has_ranged_attack(unit_type, unit->mode)     ? Order_mode::fire     :
        can_build(unit_type, Building::demolition)   ? Order_mode::demolish : Order_mode::none;
    m_go_to_result = control.check_order(Order_mode::go_to);
    m_third_result = control.check_order(m_third_order);
    if (control.is_own_turn()) {
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            m_directions[static_cast<std::size_t>(direction)] = control.find_direction_state(direction);
        }
    }
}

auto Touch_panel::get_tab() const -> Touch_tab
{
    return m_tab;
}

auto Touch_panel::get_directions() const -> const std::array<Direction_state, direction_count>&
{
    return m_directions;
}

auto Touch_panel::get_notice() const -> const char*
{
    const Player_control&      control = m_game.get_control();
    const Order_preview* const preview = control.get_preview();
    if (m_tab != Touch_tab::unit) {
        return "";
    }
    if (preview != nullptr) {
        return preview->title.c_str();
    }
    return (control.get_aim().mode != Order_mode::none) ? get_target_text(control.get_aim().mode) : control.get_message().c_str();
}

auto Touch_panel::can_command_unit() const -> bool
{
    return get_refusal() == nullptr;
}

auto Touch_panel::get_refusal() const -> const char*
{
    const Player_control& control = m_game.get_control();
    return
        !m_game.is_commanding()                             ? "The map shows an earlier time" :
        !control.is_own_turn()                              ? "It is not your turn"           :
        (control.get_selected_unit() == nullptr)            ? "No unit is selected"           :
        (m_selection_window.get_selected_city() != nullptr) ? "A city gets no such order"     : nullptr;
}

void Touch_panel::imgui()
{
    const Touch_layout& layout = m_touch_ui.get_layout();
    m_is_direction_hovered = false;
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
    // An attack is dropped by a press beside its arrow, a target on the map by what does something else
    if ((m_game.get_control().get_aim().mode == Order_mode::attack) && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_is_direction_hovered) {
        m_game.get_control().cancel_aim();
    }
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
    const Player_control& control       = m_game.get_control();
    const int             waiting_count = control.get_waiting_count();
    if (control.is_own_turn() && (waiting_count > 0)) {
        ImGui::TextDisabled("%d unit%s can still act", waiting_count, (waiting_count == 1) ? "" : "s");
    }
}

auto Touch_panel::notice_imgui(const Dp_rectangle& region) -> float
{
    constexpr float cancel_width = 88.0f;

    Player_control&            control   = m_game.get_control();
    const Order_aim&           aim       = control.get_aim();
    const Order_preview* const preview   = control.get_preview();
    const bool                 is_armed  = (aim.mode != Order_mode::none) && (aim.mode != Order_mode::attack);
    const bool                 is_good   = (preview == nullptr) || preview->is_possible;
    const std::string&         message   = control.get_message();
    const char* const          title     = (aim.mode == Order_mode::none) ? message.c_str() : ((preview != nullptr) ? preview->title.c_str() : get_target_text(aim.mode));
    const char* const          detail    = (preview != nullptr) ? preview->detail.c_str() : "";
    const char* const          hint      = (preview == nullptr) ? "" : (is_good ? get_second_tap_text(aim.mode) : "Tap another hex");
    const char* const          extra     = (aim.mode == Order_mode::none) ? "" : message.c_str(); // of another unit on its way
    if (title[0] == '\0') {
        return 0.0f;
    }
    const ImVec4& title_color = ((aim.mode == Order_mode::none) || !is_good) ? warning_color : get_text_color();
    const ImVec4& dim_color   = ImGui::GetStyle().Colors[ImGuiCol_TextDisabled];
    const std::array<std::pair<const char*, const ImVec4*>, 4> lines{{{title, &title_color}, {detail, &dim_color}, {hint, &get_text_color()}, {extra, &warning_color}}};

    // As high as its texts, up to the region, where it scrolls
    const float padding    = dp(10.0f);
    const float gap        = dp(4.0f);
    const float width      = dp(region.size.x);
    const float text_width = width - (2.0f * padding) - ImGui::GetStyle().ScrollbarSize - (is_armed ? (dp(cancel_width) + gap) : 0.0f);
    float       height     = -gap;
    for (const std::pair<const char*, const ImVec4*>& line : lines) {
        height += (line.first[0] != '\0') ? (ImGui::CalcTextSize(line.first, nullptr, false, text_width).y + gap) : 0.0f;
    }
    height = std::max(height + (2.0f * padding), get_touch_item_size() + (is_armed ? (2.0f * padding) : 0.0f));
    const float height_dp = std::min(std::ceil(height / get_pixels_per_dp()) + 1.0f, region.size.y);

    const Touch_place place{Dp_rectangle{.position = {region.position.x, region.bottom() - height_dp}, .size = {region.size.x, height_dp}}};
    ImGui::SetCursorScreenPos(place.min);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, notice_color);
    ImGui::PushStyleColor(ImGuiCol_Border, (aim.mode == Order_mode::attack) ? attack_colors.border : (is_armed ? waiting_color : ImGui::GetStyle().Colors[ImGuiCol_Border]));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{padding, padding});
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, dp(8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, dp(1.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{gap, gap});
    const bool is_shown = ImGui::BeginChild("##notice", place.get_size(), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    bool is_canceled = false;
    if (is_shown) {
        const ImVec2 corner = ImGui::GetCursorPos();
        if (is_armed) {
            ImGui::SetCursorPosX(corner.x + text_width + gap);
            is_canceled = ImGui::Button("Cancel", ImVec2{dp(cancel_width), 0.0f});
            ImGui::SetCursorPos(corner);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{gap, gap});
        ImGui::PushTextWrapPos(corner.x + text_width);
        for (const std::pair<const char*, const ImVec4*>& line : lines) {
            if (line.first[0] != '\0') {
                ImGui::PushStyleColor(ImGuiCol_Text, *line.second);
                ImGui::TextUnformatted(line.first);
                ImGui::PopStyleColor();
            }
        }
        ImGui::PopTextWrapPos();
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    if (is_canceled) {
        control.cancel_aim();
    }
    return height_dp;
}

void Touch_panel::unit_info_imgui(const Dp_rectangle& whole_region)
{
    constexpr float notice_gap       = 8.0f;
    constexpr float least_info_height = 48.0f;

    Dp_rectangle region        = whole_region;
    const float  notice_height = notice_imgui(whole_region);
    if (notice_height > 0.0f) {
        region.size.y -= notice_height + notice_gap;
        if (region.size.y < least_info_height) {
            return;
        }
    }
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
            m_game.get_control().cancel_aim(); // also when no other unit can act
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
    ImGui::BeginDisabled(m_game.get_recap().is_holding());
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
    const Touch_place      place     {region};
    const Direction_state& state     {m_directions[static_cast<std::size_t>(direction)]};
    const Order_aim&       aim       {m_game.get_control().get_aim()};
    const Direction_use    use       {can_command_unit() ? state.use : Direction_use::blocked};
    const bool             is_waiting{(use == Direction_use::attack) && (aim.mode == Order_mode::attack) && (aim.target == state.position)};
    ImGui::SetCursorScreenPos(place.min);
    const bool is_pressed = ImGui::InvisibleButton(c_direction_labels[static_cast<std::size_t>(direction)], place.get_size());
    m_is_direction_hovered = m_is_direction_hovered || ImGui::IsItemHovered();

    Hex_colors colors = (use == Direction_use::blocked) ? blocked_colors : ((use != Direction_use::attack) ? move_colors : (is_waiting ? waiting_colors : attack_colors));
    if (ImGui::IsItemActive()) {
        colors.fill = ImGui::GetStyle().Colors[ImGuiCol_ButtonActive];
    }
    draw_hex(place, colors);

    // What the color says is said by a word or a number too
    std::array<char, 16> chance;
    const char*          caption = "";
    if (is_waiting) {
        caption = "Attack";
    } else if (use == Direction_use::attack) {
        *fmt::format_to_n(chance.data(), chance.size() - 1, "{:.0f} %", 100.0 * state.win).out = '\0';
        caption = chance.data();
    } else if (use == Direction_use::load) {
        caption = "Load";
    } else if (use == Direction_use::unload) {
        caption = "Unload";
    } else if (use == Direction_use::move) {
        caption = (state.risk == Step_risk::fuel) ? "Fuel?" : ((state.risk == Step_risk::terrain_damage) ? "Risk" : "");
    }
    const ImVec4& color   = (use == Direction_use::blocked) ? arrow_disabled_color : get_text_color();
    const float   degrees = 60.0f * static_cast<float>(direction);
    const ImVec2  size    = place.get_size();
    const ImVec2  center  = place.get_center();
    if (caption[0] == '\0') {
        draw_arrow(center, 0.36f * size.y, degrees, color);
    } else {
        Touch_place lower = place;
        lower.min = ImVec2{place.min.x + (0.16f * size.x), center.y};
        lower.max = ImVec2{place.max.x - (0.16f * size.x), place.max.y - (0.12f * size.y)};
        draw_arrow(ImVec2{center.x, center.y - (0.20f * size.y)}, 0.27f * size.y, degrees, color);
        fitted_text(lower, 15.0f, ImVec2{0.5f, 0.5f}, color, caption);
    }
    if (is_pressed) {
        m_game.tap_direction(direction);
    }
}

void Touch_panel::skip_button(const Dp_rectangle& region)
{
    const Touch_place place     {region};
    const bool        can_skip  {can_command_unit()};
    ImGui::SetCursorScreenPos(place.min);
    if (ImGui::InvisibleButton("Skip", place.get_size())) {
        m_game.order_by_player([this]() -> void { m_game.get_control().skip_selected(); });
    }
    if (!can_skip) {
        return; // as in the draft: nothing is drawn in the middle
    }
    Hex_colors colors = skip_colors;
    if (ImGui::IsItemActive()) {
        colors.fill = ImGui::GetStyle().Colors[ImGuiCol_ButtonActive];
    }
    draw_hex(place, colors);
    fitted_text(place, 16.0f, ImVec2{0.5f, 0.5f}, get_text_color(), "Skip");
}

void Touch_panel::toggle_info(const Unit_info info)
{
    m_unit_info = (m_unit_info == info) ? Unit_info::condition : info;
}

auto Touch_panel::order_button(const char* const label, const Dp_rectangle& region, const Button_look look, const char* const text, const char* const reason) -> bool
{
    const char* const refusal = get_refusal();
    const char* const why_not = (refusal != nullptr) ? refusal : reason;
    if (!region_button(label, region, (why_not != nullptr) ? Button_look::disabled : look, text)) {
        return false;
    }
    if (!m_game.is_commanding() || (why_not == nullptr)) {
        return true; // Game::run_order() goes back to now
    }
    m_game.get_control().cancel_aim();
    m_game.get_control().show_message(why_not);
    return false;
}

void Touch_panel::order_mode_button(const char* const label, const Dp_rectangle& region, const Order_mode mode, const char* const text)
{
    const Command_result result = (mode == Order_mode::go_to) ? m_go_to_result : m_third_result;
    const bool           is_on  = m_game.get_control().get_aim().mode == mode;
    if (order_button(label, region, is_on ? Button_look::selected : Button_look::normal, text, (result != Command_result::ok) ? c_str(result) : nullptr)) {
        m_game.tap_order_mode(mode);
    }
}

void Touch_panel::commands_imgui(const Touch_layout& layout)
{
    Player_control&   control      = m_game.get_control();
    const Unit* const unit         = control.get_selected_unit();
    const bool        is_on_sentry = (unit != nullptr) && control.get_orders().is_on_sentry(unit->id);
    const auto get_look = [this](const Unit_info info) -> Button_look { return (m_unit_info == info) ? Button_look::selected : Button_look::normal; };

    ImGui::BeginDisabled(m_game.get_recap().is_holding());
    if (order_button("Sentry", layout.commands[0], Button_look::normal, is_on_sentry ? "Wake Up" : "Sentry", nullptr)) {
        m_game.order_by_player([&control]() -> void { control.toggle_sentry_selected(); });
    }
    order_mode_button("Go To", layout.commands[1], Order_mode::go_to, "Go To");
    switch (m_third_order) {
        case Order_mode::unload:   order_mode_button("Unload",   layout.commands[2], m_third_order, "Unload");   break;
        case Order_mode::fire:     order_mode_button("Fire At",  layout.commands[2], m_third_order, "Fire At");  break;
        case Order_mode::demolish: order_mode_button("Demolish", layout.commands[2], m_third_order, "Demolish"); break;
        default: {
            const bool can_load = m_selection_window.has_load_options() || (m_unit_info == Unit_info::load);
            if (order_button("Load", layout.commands[2], get_look(Unit_info::load), "Load", can_load ? nullptr : "Load: no unit that it carries is beside it")) {
                m_game.order_by_player([this]() -> void { toggle_info(Unit_info::load); });
            }
            break;
        }
    }
    if (order_button("More", layout.commands[3], get_look(Unit_info::more), "More", nullptr)) {
        m_game.order_by_player([this]() -> void { toggle_info(Unit_info::more); });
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
        m_game.get_control().cancel_aim();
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
