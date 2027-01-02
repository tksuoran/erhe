#include "game/touch_panel.hpp"

#include "game/direction_button.hpp"
#include "game/game.hpp"
#include "game/game_window.hpp"
#include "game/cities_window.hpp"
#include "game/city_view.hpp"
#include "game/reports_window.hpp"
#include "game/selection_window.hpp"
#include "game/tile_button.hpp"
#include "game/ui_style.hpp"
#include "game/units_window.hpp"
#include "building.hpp"
#include "key_group.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "touch_icons.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace power_deluxe {

namespace {

constexpr std::array<const char*, touch_tab_count>  c_tab_labels{"Unit", "City", "Reports", "Game"}; // in the order of Touch_tab
constexpr std::array<const char*, direction_count>  c_direction_labels{"North", "North East", "South East", "South", "South West", "North West"};

constexpr ImVec4 notice_color           {0.059f, 0.075f, 0.098f, 1.0f};
constexpr ImVec4 blocked_tile_text_color{0.600f, 0.655f, 0.725f, 1.0f}; // brighter than on the plain fill

// The label of the item, which never changes, and the icon; a building has the terrain that it makes in place of one
class Command_look
{
public:
    const char* label;
    const char* icon;
};

[[nodiscard]] auto get_look(const Unit_command command) -> Command_look
{
    switch (command) {
        case Unit_command::sentry:      return {"Sentry",   touch_icons::c_bed};
        case Unit_command::go_to:       return {"Go To",    touch_icons::c_map_marker};
        case Unit_command::disband:     return {"Disband",  touch_icons::c_trash_can};
        case Unit_command::capture:     return {"Capture",  touch_icons::c_flag_variant};
        case Unit_command::load:        return {"Load",     touch_icons::c_tray_arrow_down};
        case Unit_command::unload:      return {"Unload",   touch_icons::c_tray_arrow_up};
        case Unit_command::fire:        return {"Fire At",  touch_icons::c_crosshairs};
        case Unit_command::change_mode: return {"Hide",     touch_icons::c_eye_off};
        case Unit_command::plain:       return {"Plain",    ""};
        case Unit_command::road:        return {"Road",     ""};
        case Unit_command::field:       return {"Field",    ""};
        case Unit_command::fortress:    return {"Fortress", ""};
        case Unit_command::bridge:      return {"Bridge",   ""};
        case Unit_command::demolish:    return {"Demolish", touch_icons::c_hammer};
        default:                        return {"",         ""};
    }
}

[[nodiscard]] auto get_order_mode(const Unit_command command) -> Order_mode
{
    switch (command) {
        case Unit_command::go_to:    return Order_mode::go_to;
        case Unit_command::fire:     return Order_mode::fire;
        case Unit_command::unload:   return Order_mode::unload;
        case Unit_command::load:     return Order_mode::load;
        case Unit_command::demolish: return Order_mode::demolish;
        default:                     return Order_mode::none;
    }
}

[[nodiscard]] auto get_group(const Unit_command command) -> Key_group
{
    return (get_building(command) != Building::none) ? Key_group::engineers : Key_group::orders;
}

// Of Disband: red as a warning, unlike the group of the orders
[[nodiscard]] auto get_disband_colors(const Button_look look) -> Button_colors
{
    constexpr ImVec4 red     {0.930f, 0.230f, 0.220f, 1.0f};
    constexpr ImVec4 dark_red{0.270f, 0.050f, 0.055f, 1.0f};
    constexpr ImVec4 light   {1.000f, 0.930f, 0.920f, 1.0f};
    switch (look) {
        case Button_look::disabled: return get_group_colors(Key_group::orders, look);
        case Button_look::selected: return Button_colors{red, red, light, light};
        default:                    return Button_colors{dark_red, red, light, light};
    }
}

// What an armed order waits for
[[nodiscard]] auto get_target_text(const Order_mode mode) -> const char*
{
    switch (mode) {
        case Order_mode::go_to:    return "Go To: tap the hex to go to";
        case Order_mode::fire:     return "Fire At: tap a hex with a violet dot";
        case Order_mode::demolish: return "Demolish: tap a hex with a violet dot";
        case Order_mode::unload:   return "Unload: tap a green hex, or its arrow";
        case Order_mode::load:     return "Load: tap a unit above";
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
    Map_window&                  map_window,
    Reports_window&              reports_window,
    Selection_window&            selection_window,
    const Touch_ui&              touch_ui
)
    : Imgui_window      {imgui_renderer, imgui_windows, "Panel", "touch_panel"}
    , m_game            {game}
    , m_game_window     {game_window}
    , m_map_window      {map_window}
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
    m_tab_before_recap.reset();
    m_shown_unit = no_unit_id;
    m_shown_city = no_unit_id;
    m_renamed_city = no_unit_id;
    m_opens_rename = false;
    cancel_waiting();
    update_orders();
    show_window();
}

void Touch_panel::end()
{
    cancel_waiting();
    clear_orders();
    hide_window();
}

void Touch_panel::clear_orders()
{
    m_directions     .fill(Direction_state{});
    m_direction_hexes.fill(Direction_hex{});
    m_commands       .fill(Command_state{});
}

void Touch_panel::show_tab(const Touch_tab tab)
{
    if (tab != m_tab) {
        m_tab = tab;
        m_game.get_control().cancel_aim();
        cancel_waiting();
    }
}

void Touch_panel::show_selection()
{
    show_tab((m_selection_window.get_selected_city() != nullptr) ? Touch_tab::city : Touch_tab::unit);
}

void Touch_panel::begin_recap()
{
    m_tab_before_recap = m_tab;
    show_tab(Touch_tab::reports);
}

void Touch_panel::end_recap()
{
    if (!m_tab_before_recap.has_value()) {
        return; // the map was only held
    }
    const Touch_tab before = m_tab_before_recap.value();
    m_tab_before_recap.reset();
    if (m_tab != Touch_tab::reports) {
        return;
    }
    if ((before == Touch_tab::unit) || (before == Touch_tab::city)) {
        show_selection();
    } else {
        show_tab(before);
    }
}

void Touch_panel::on_change()
{
    update_orders();
    // A question stays while what it says stays
    const Player_view* const view = m_game.get_view_source().get_view();
    if (m_product_question.is_asked() && ((view == nullptr) || (get_city_view().city != m_product_question.city) || !m_product_question.is_valid(*view))) {
        cancel_waiting();
    }
    const Unit* const unit    = m_game.get_view_source().get_selected_unit();
    const unit_id_t   unit_id = (unit != nullptr) ? unit->id : no_unit_id;
    const Unit* const city    = m_selection_window.get_selected_city();
    const unit_id_t   city_id = (city != nullptr) ? city->id : no_unit_id;
    if (!can_drag() || (unit_id != m_shown_unit) || (city_id != m_shown_city)) {
        m_drag.reset();
        m_risky_direction.reset();
    }
    if ((unit_id == m_shown_unit) && (city_id == m_shown_city)) {
        return;
    }
    m_shown_unit = unit_id;
    m_shown_city = city_id;
    if ((m_tab == Touch_tab::unit) || (m_tab == Touch_tab::city)) {
        show_selection();
    }
}

void Touch_panel::update_orders()
{
    clear_orders();
    update_direction_hexes();
    Player_control&   control = m_game.get_control();
    const Unit* const unit    = control.get_selected_unit();
    if (!m_game.is_commanding() || (unit == nullptr)) {
        return;
    }
    const Tiles&     tiles     = *control.get_tiles();
    const Unit_type& unit_type = tiles.get_unit_type(unit->type);
    const Map&                map     = control.get_view()->known_terrain.terrain;
    const Terrain_type&       terrain = get_terrain_type_at(tiles, map, unit->location);
    const Unit_command_places places  = get_command_places(tiles, unit_type);
    for (std::size_t i = 0; i < places.size(); ++i) {
        const Building building = get_building(places[i]);
        m_commands[i] = Command_state{
            .command = places[i],
            .reason  = find_reason(places[i]),
            .turns   = (building != Building::none) ? get_build_turns(unit_type, building, terrain) : 0
        };
        if ((building != Building::none) && (building != Building::demolition)) {
            const terrain_t built = find_building_terrain(tiles, map, unit->location, building).value_or(get_building_info(building).terrain); // a bridge without an end
            m_commands[i].terrain_tile = get_placed_tile(tiles, map, unit->location, built);
        }
    }
    if (control.is_own_turn()) {
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            m_directions[static_cast<std::size_t>(direction)] = control.find_direction_state(direction);
        }
    }
}

// Also of an earlier time and in the turn of another player
void Touch_panel::update_direction_hexes()
{
    const Unit* const        unit = m_game.get_view_source().get_selected_unit();
    const Player_view* const view = m_game.get_view_source().get_view();
    if ((unit == nullptr) || (view == nullptr)) {
        return;
    }
    const Known_terrain& known = view->known_terrain;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate position = known.terrain.neighbor(unit->location, direction);
        Direction_hex&        hex      = m_direction_hexes[static_cast<std::size_t>(direction)];
        hex.position = position;
        if (known.is_known(position)) {
            hex.terrain_tile = known.terrain.get_terrain_tile(position);
        }
        hex.units     = m_game.get_map_presenter().find_units(position);
        hex.has_enemy = hex.units.has_value() && (hex.units.value().player != view->player);
    }
}

auto Touch_panel::find_reason(const Unit_command command) -> const char*
{
    Command_result result = Command_result::ok;
    switch (command) {
        case Unit_command::none:
        case Unit_command::sentry:
        case Unit_command::disband: {
            break;
        }
        case Unit_command::capture: {
            result = m_selection_window.get_capture_result();
            break;
        }
        case Unit_command::change_mode: {
            result = m_selection_window.get_mode_result();
            break;
        }
        case Unit_command::load: {
            const Load_choice choice = m_selection_window.get_load_choice();
            result = m_game.get_control().check_order(Order_mode::load);
            if ((result == Command_result::ok) && !choice.has_options) {
                return "Load: no unit that it carries is beside it";
            }
            if ((result == Command_result::ok) && (choice.possible_count == 0)) {
                result = choice.refusal;
            }
            break;
        }
        case Unit_command::go_to:
        case Unit_command::unload:
        case Unit_command::fire:
        case Unit_command::demolish: {
            result = m_game.get_control().check_order(get_order_mode(command));
            break;
        }
        default: {
            result = m_selection_window.get_build_result(get_building(command));
            break;
        }
    }
    return (result != Command_result::ok) ? c_str(result) : nullptr;
}

auto Touch_panel::get_commands() const -> const std::array<Command_state, touch_command_count>&
{
    return m_commands;
}

void Touch_panel::end_turn()
{
    m_game.get_control().cancel_aim();
    m_ends_turn = true;
}

auto Touch_panel::get_tab() const -> Touch_tab
{
    return m_tab;
}

auto Touch_panel::get_directions() const -> const std::array<Direction_state, direction_count>&
{
    return m_directions;
}

auto Touch_panel::get_direction_position(const direction_t direction) const -> Tile_coordinate
{
    return m_direction_hexes[static_cast<std::size_t>(direction)].position;
}

auto Touch_panel::get_direction_drawing(const direction_t direction) const -> Direction_drawing
{
    const Direction_state& state      = m_directions     [static_cast<std::size_t>(direction)];
    const Direction_hex&   hex        = m_direction_hexes[static_cast<std::size_t>(direction)];
    const Order_aim&       aim        = m_game.get_control().get_aim();
    const Direction_use    use        = can_command_unit() ? state.use : Direction_use::blocked;
    const bool             is_waiting = (use == Direction_use::attack) && (aim.mode == Order_mode::attack) && (aim.target == state.position);
    return Direction_drawing{
        .use          = use,
        .risk         = state.risk,
        .win          = state.win,
        .emphasis     = is_waiting ? Direction_emphasis::waiting : Direction_emphasis::none,
        .terrain_tile = hex.terrain_tile,
        .units        = hex.units,
        .has_enemy    = hex.has_enemy
    };
}

auto Touch_panel::get_card() const -> const Unit_card&
{
    return m_selection_window.get_card();
}

auto Touch_panel::get_notice() const -> const char*
{
    const Player_control&      control = m_game.get_control();
    const Order_preview* const preview = control.get_preview();
    if (m_tab == Touch_tab::city) {
        return m_product_question.is_asked() ? m_product_question.title.data() : control.get_message().c_str();
    }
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
    const std::optional<direction_t> gesture_direction = panel_drag_imgui(); // before the buttons, which a gesture takes from the finger
    tabs_imgui(layout);
    switch (m_tab) {
        case Touch_tab::unit: {
            if ((layout.info_density == Info_density::compact) && (m_game.get_control().get_aim().mode == Order_mode::load)) {
                unit_info_imgui(layout.list); // the choice has the room of the buttons
                break;
            }
            unit_info_imgui (layout.info);
            next_unit_imgui (layout);
            directions_imgui(layout);
            commands_imgui  (layout);
            break;
        }
        case Touch_tab::city: {
            city_info_imgui(layout.city_info);
            products_imgui (layout);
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
    if (gesture_direction.has_value()) {
        move_by_gesture(*gesture_direction);
    }
    if (m_ends_turn) {
        m_ends_turn = false;
        m_game_window.end_turn();
    }
    // An attack is dropped by a press beside its arrow, a target on the map by what does something else
    if ((m_game.get_control().get_aim().mode == Order_mode::attack) && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !m_is_direction_hovered) {
        m_game.get_control().cancel_aim();
    }
    if (m_game.is_turn_to_confirm()) {
        turn_question_imgui(); // alone, before all other questions
    } else {
        risk_question_imgui();
        m_selection_window.questions_imgui();
        m_game_window     .questions_imgui();
    }
    m_game_window     .map_notices_imgui(layout.map_notices);
    rename_imgui();
    drag_imgui();
}

void Touch_panel::turn_question_imgui()
{
    constexpr const char* title = "Your turn##turn";
    if (!ImGui::IsPopupOpen(title)) {
        ImGui::OpenPopup(title);
    }
    if (!begin_question(title)) {
        return;
    }
    const Player_view* const view = m_game.get_control().get_view();
    if (view != nullptr) {
        const Turn_summary& summary = m_game.get_control().get_turn_summary();
        ImGui::Text("Turn %d", view->turn);
        ImGui::Spacing();
        ImGui::Text("Units attacked: %d", summary.get_attacked_count());
        ImGui::Text("Units lost: %d",     summary.get_lost_count());
        ImGui::Text("Units produced: %d", summary.get_produced_count());
        ImGui::Spacing();
        ImGui::TextUnformatted("Enemy units seen");
        for (int player = 0; player < static_cast<int>(view->players.size()); ++player) {
            const Public_player& other = view->players[static_cast<std::size_t>(player)];
            if ((player != view->player) && !other.eliminated) {
                ImGui::Text("%s: %d", other.name.c_str(), summary.get_seen_count(player));
            }
        }
    }
    ImGui::Spacing();
    if (question_button("Ok")) {
        m_game.confirm_turn();
        ImGui::CloseCurrentPopup();
    }
    end_question();
}

void Touch_panel::tabs_imgui(const Touch_layout& layout)
{
    for (std::size_t i = 0; i < touch_tab_count; ++i) {
        const Touch_tab tab = static_cast<Touch_tab>(i);
        const int       new_count = (tab == Touch_tab::reports) ? m_game.get_view_source().get_reports().get_new_count() : 0;
        if (region_button(c_tab_labels[i], layout.tabs[i], (tab == m_tab) ? Button_look::selected : Button_look::normal, (new_count > 0) ? nullptr : c_tab_labels[i])) {
            show_tab(tab);
        }
        if (new_count > 0) {
            std::array<char, 24> text;
            *fmt::format_to_n(text.data(), text.size() - 1, "{} {}", c_tab_labels[i], new_count).out = '\0';
            fitted_text(Touch_place{layout.tabs[i]}, 16.0f, ImVec2{0.5f, 0.5f}, new_color, text.data());
        }
    }
}

auto Touch_panel::unit_notice_imgui(const Dp_rectangle& region) -> float
{
    Player_control&            control   = m_game.get_control();
    const Order_aim&           aim       = control.get_aim();
    const Order_preview* const preview   = control.get_preview();
    const bool                 is_armed  = (aim.mode != Order_mode::none) && (aim.mode != Order_mode::attack);
    const bool                 is_good   = (preview == nullptr) || preview->is_possible;
    const std::string&         message   = control.get_message();
    const Notice notice{
        .title       = (aim.mode == Order_mode::none) ? message.c_str() : ((preview != nullptr) ? preview->title.c_str() : get_target_text(aim.mode)),
        .detail      = (preview != nullptr) ? preview->detail.c_str() : "",
        .hint        = (preview == nullptr) ? "" : (is_good ? get_second_tap_text(aim.mode) : "Tap another hex"),
        .extra       = (aim.mode == Order_mode::none) ? "" : message.c_str(), // of another unit on its way
        .title_color = ((aim.mode == Order_mode::none) || !is_good) ? &warning_color : &get_text_color(),
        .border      = (aim.mode == Order_mode::attack) ? &attack_colors.border : (is_armed ? &waiting_color : nullptr),
        .has_cancel  = is_armed
    };
    Notice_press press  = Notice_press::none;
    const float  height = notice_imgui(region, notice, press);
    if (press == Notice_press::cancel) {
        control.cancel_aim();
    }
    return height;
}

auto Touch_panel::notice_imgui(const Dp_rectangle& region, const Notice& notice, Notice_press& out_press) -> float
{
    const bool        has_cancel = notice.has_cancel;
    const char* const title      = notice.title;
    if (title[0] == '\0') {
        return 0.0f;
    }
    const ImVec4& dim_color   = ImGui::GetStyle().Colors[ImGuiCol_TextDisabled];
    const std::array<std::pair<const char*, const ImVec4*>, 4> lines{{{title, notice.title_color}, {notice.detail, &dim_color}, {notice.hint, &get_text_color()}, {notice.extra, &warning_color}}};

    // As high as its texts, up to the region, where it scrolls
    const bool  is_compact   = m_touch_ui.get_layout().info_density == Info_density::compact;
    const float cancel_width = is_compact ? 76.0f : 100.0f;
    const float padding      = dp(is_compact ? 4.0f : 10.0f);
    const float gap          = dp(is_compact ? 1.0f : 4.0f);
    const float width        = dp(region.size.x);
    const float text_width   = width - (2.0f * padding) - (is_compact ? 0.0f : ImGui::GetStyle().ScrollbarSize) - (has_cancel ? (dp(cancel_width) + gap) : 0.0f);
    const auto  get_height   = [&lines, gap, text_width]() -> float {
        float sum = -gap;
        for (const std::pair<const char*, const ImVec4*>& line : lines) {
            sum += (line.first[0] != '\0') ? (ImGui::CalcTextSize(line.first, nullptr, false, text_width).y + gap) : 0.0f;
        }
        return sum;
    };
    // A compact one does not scroll: its font gets smaller until all lines fit
    constexpr float least_font_share = 0.6f;
    const float     usual_font_size  = ImGui::GetStyle().FontSizeBase;
    float           font_share       = 1.0f;
    float           height           = get_height();
    while (is_compact && (height > (dp(region.size.y) - (2.0f * padding) - 1.0f)) && (font_share > least_font_share)) {
        font_share -= 0.05f;
        ImGui::PushFont(nullptr, usual_font_size * font_share);
        height = get_height();
        ImGui::PopFont();
    }
    height = std::max(height + (2.0f * padding), get_touch_item_size() + (has_cancel ? (2.0f * padding) : 0.0f));
    const float height_dp = std::min(std::ceil(height / get_pixels_per_dp()) + 1.0f, region.size.y);

    const Touch_place place{Dp_rectangle{.position = {region.position.x, region.bottom() - height_dp}, .size = {region.size.x, height_dp}}};
    ImGui::SetCursorScreenPos(place.min);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, notice_color);
    ImGui::PushStyleColor(ImGuiCol_Border, (notice.border != nullptr) ? *notice.border : ImGui::GetStyle().Colors[ImGuiCol_Border]);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{padding, padding});
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, dp(8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, dp(1.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{gap, gap});
    const bool is_shown = ImGui::BeginChild("##notice", place.get_size(), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoSavedSettings | (is_compact ? ImGuiWindowFlags_NoScrollbar : 0));
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
    bool is_canceled = false;
    if (is_shown) {
        const ImVec2 corner = ImGui::GetCursorPos();
        if (has_cancel) {
            Touch_place  cancel_place = place;
            const ImVec2 screen       = ImGui::GetCursorScreenPos();
            cancel_place.min = ImVec2{screen.x + text_width + gap, screen.y};
            cancel_place.max = ImVec2{cancel_place.min.x + dp(cancel_width), screen.y + get_touch_item_size()};
            is_canceled = hexagon_button("Cancel", cancel_place, Button_look::normal, "Cancel");
            ImGui::SetCursorPos(corner);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{gap, gap});
        ImGui::PushTextWrapPos(corner.x + text_width);
        ImGui::PushFont(nullptr, usual_font_size * font_share);
        for (const std::pair<const char*, const ImVec4*>& line : lines) {
            if (line.first[0] != '\0') {
                ImGui::PushStyleColor(ImGuiCol_Text, *line.second);
                ImGui::TextUnformatted(line.first);
                ImGui::PopStyleColor();
            }
        }
        ImGui::PopFont();
        ImGui::PopTextWrapPos();
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    if (is_canceled) {
        out_press = Notice_press::cancel;
    }
    return height_dp;
}

auto Touch_panel::get_info_padding() const -> float
{
    return (m_touch_ui.get_layout().info_density == Info_density::compact) ? 4.0f : 8.0f;
}

void Touch_panel::unit_info_imgui(const Dp_rectangle& whole_region)
{
    constexpr float notice_gap       = 8.0f;
    constexpr float least_info_height = 48.0f;

    Dp_rectangle region        = whole_region;
    const float  notice_height = unit_notice_imgui(whole_region);
    if (notice_height > 0.0f) {
        region.size.y -= notice_height + notice_gap;
        if (region.size.y < least_info_height) {
            return;
        }
    }
    const bool is_choice  = m_game.get_control().get_aim().mode == Order_mode::load;
    const bool is_compact = m_touch_ui.get_layout().info_density == Info_density::compact;
    if (begin_region("##unit_info", region, get_info_padding(), (is_compact && !is_choice) ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None)) {
        if (is_choice) {
            m_selection_window.load_choice_imgui();
        } else if (is_compact) {
            m_selection_window.compact_unit_info_imgui(m_imgui_renderer.material_design_font());
        } else {
            m_selection_window.unit_info_imgui();
        }
    }
    end_region();
}

// Prev, Skip or Next; without an icon the symbol is an arrow
auto Touch_panel::choose_button(const char* const label, const Dp_rectangle& region, const Symbol_side side, const bool is_possible, const char* const icon) -> bool
{
    constexpr float      symbol_size = 20.0f;
    const Button_colors  colors    {get_group_colors(Key_group::choose, is_possible ? Button_look::normal : Button_look::disabled)};
    const Button_colors  held      {get_group_colors(Key_group::choose, Button_look::selected)};
    const Touch_place    place     {region};
    const bool           is_pressed{hexagon_button(label, place, colors, held, nullptr)};
    const Button_colors& shown     {ImGui::IsItemActive() ? held : colors};
    ImFont* const        icon_font {m_imgui_renderer.material_design_font()};
    if (region.size.x < (1.5f * region.size.y)) { // as a command: the symbol over the text
        const ImVec2 symbol_center{place.get_center().x, place.min.y + (0.32f * place.get_size().y)};
        if (icon == nullptr) {
            draw_arrow(symbol_center, 0.36f * place.get_size().y, (side == Symbol_side::left) ? -90.0f : 90.0f, shown.symbol);
        } else if (icon_font != nullptr) {
            draw_icon(icon_font, symbol_center, 0.38f * place.get_size().y, shown.symbol, icon);
        }
        fitted_text(get_hexagon_line_place(place, 0.67f, 0.26f), 14.0f, ImVec2{0.5f, 0.5f}, shown.text, label);
        return is_pressed;
    }
    const float          room      {dp(symbol_size) + dp(4.0f)};
    Touch_place          text      {get_hexagon_text_place(place)};
    const float          width     {std::min(ImGui::CalcTextSize(label).x, std::max(1.0f, text.get_size().x - room))};
    const float          x         {std::round(place.get_center().x - (0.5f * (width + room)))};
    text.min.x = (side == Symbol_side::left) ? (x + room) : x;
    text.max.x = text.min.x + width + 1.0f;
    fitted_text(text, 16.0f, ImVec2{0.5f, 0.5f}, shown.text, label);
    const ImVec2 center{(side == Symbol_side::left) ? (x + (0.5f * dp(symbol_size))) : (text.max.x + room - (0.5f * dp(symbol_size))), place.get_center().y};
    if (icon == nullptr) {
        draw_arrow(center, dp(symbol_size), (side == Symbol_side::left) ? -90.0f : 90.0f, shown.symbol);
    } else if (icon_font != nullptr) {
        draw_icon(icon_font, center, dp(symbol_size + 4.0f), shown.symbol, icon);
    }
    return is_pressed;
}

// Previous Unit and Next Unit of the Game window, on the Unit and on the City tab
auto Touch_panel::next_imgui(const Dp_rectangle& previous, const Dp_rectangle& next) -> std::optional<Search_direction>
{
    std::optional<Search_direction> pressed;
    ImGui::BeginDisabled(!m_game.get_control().is_own_turn());
    if (choose_button("Prev", previous, Symbol_side::left, true, nullptr)) {
        pressed = Search_direction::previous;
    }
    if (choose_button("Next", next, Symbol_side::right, true, nullptr)) {
        pressed = Search_direction::next;
    }
    ImGui::EndDisabled();
    return pressed;
}

void Touch_panel::select_next(const Search_direction direction)
{
    m_game.show_now();
    Player_control& control = m_game.get_control();
    control.cancel_aim(); // also when no other unit can act
    cancel_waiting();
    const Unit* const selected = control.get_selected_unit();
    const unit_id_t   found    = control.find_next(direction);
    if ((found == no_unit_id) || ((selected != nullptr) && (selected->id == found))) {
        control.show_message("Nothing else needs an order");
        return;
    }
    control.select_next(direction);
}

// The two and Skip
void Touch_panel::next_unit_imgui(const Touch_layout& layout)
{
    const std::optional<Search_direction> direction = next_imgui(layout.previous, layout.next);
    if (direction.has_value()) {
        select_next(direction.value());
    }
    const char* const refusal = get_refusal();
    ImGui::BeginDisabled(m_game.get_recap().is_holding());
    if (choose_button("Skip", layout.skip, Symbol_side::left, refusal == nullptr, touch_icons::c_skip_next)) {
        if (!m_game.is_commanding() || (refusal == nullptr)) {
            m_game.order_by_player([this]() -> void { m_game.get_control().skip_selected(); }); // or goes back to now
        } else {
            m_game.get_control().cancel_aim();
            m_game.get_control().show_message(refusal);
        }
    }
    ImGui::EndDisabled();
}

void Touch_panel::directions_imgui(const Touch_layout& layout)
{
    unit_image_imgui(layout.center);
    ImGui::BeginDisabled(m_game.get_recap().is_holding());
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        direction_button(layout.direction_buttons[static_cast<std::size_t>(direction)], direction);
    }
    ImGui::EndDisabled();
}

void Touch_panel::unit_image_imgui(const Dp_rectangle& region)
{
    const Unit* const        unit  = m_game.get_view_source().get_selected_unit();
    const Player_view* const view  = m_game.get_view_source().get_view();
    if ((unit != nullptr) && (view != nullptr)) {
        const Touch_place   place{region};
        const Hexagon_state item {hexagon_item("Center Map", place)};
        if (item.is_held) {
            const Button_colors colors = get_button_colors(Button_look::selected);
            draw_hexagon(place, colors.fill, colors.border, 1.0f);
        }
        if (item.is_pressed) {
            m_game.center_map(unit->location);
        }
        m_selection_window.draw_unit(*unit, place.get_center(), 0.68f * place.get_size().y);
    }
}

void Touch_panel::direction_button(const Dp_rectangle& region, const direction_t direction)
{
    const Touch_place   place  {region};
    const Hexagon_state item   {hexagon_item(c_direction_labels[static_cast<std::size_t>(direction)], place)};
    Direction_drawing   drawing{get_direction_drawing(direction)};
    m_is_direction_hovered = m_is_direction_hovered || item.is_hovered;
    if (item.is_held && (drawing.emphasis == Direction_emphasis::none)) {
        drawing.emphasis = Direction_emphasis::held;
    }
    draw_direction_button(m_selection_window.get_tile_renderer(), place, direction, drawing, m_imgui_renderer.material_design_font());
    if (item.is_pressed) {
        m_game.tap_direction(direction);
    }
}

void Touch_panel::commands_imgui(const Touch_layout& layout)
{
    const std::array<Command_state, touch_command_count> commands = m_commands; // a press can change them, and the places are of these
    Command_rectangles                                   places;
    for (std::size_t i = 0; i < commands.size(); ++i) {
        const Command_state& state    = commands[i];
        const bool           is_shown = (layout.command_display == Command_display::all) || (state.reason == nullptr);
        if ((state.command != Unit_command::none) && is_shown) {
            places[i] = layout.commands[i];
        }
    }
    if (layout.command_display == Command_display::possible_first) {
        places = fill_command_slots(layout, places);
        // One that is not possible is grey at its place, unless another command has that place
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const Dp_rectangle& home     = layout.commands[i];
            const bool          is_taken = std::any_of(
                places.begin(), places.end(),
                [&home](const std::optional<Dp_rectangle>& other) -> bool { return other.has_value() && (other.value().position == home.position); }
            );
            if ((commands[i].command != Unit_command::none) && !places[i].has_value() && !is_taken) {
                places[i] = home;
            }
        }
    }
    ImGui::BeginDisabled(m_game.get_recap().is_holding());
    for (std::size_t i = 0; i < commands.size(); ++i) {
        if (places[i].has_value()) {
            command_button(places[i].value(), commands[i]);
        }
    }
    ImGui::EndDisabled();
}

// One that is not possible looks disabled, and a press tells the reason
void Touch_panel::command_button(const Dp_rectangle& region, const Command_state& state)
{
    const Player_control& control   = m_game.get_control();
    const Unit* const     unit      = control.get_selected_unit();
    const char* const     refusal   = get_refusal();
    const char* const     reason    = (refusal != nullptr) ? refusal : state.reason;
    const Order_mode      mode      = get_order_mode(state.command);
    const bool            is_armed  = (mode != Order_mode::none) && (control.get_aim().mode == mode);
    const Command_look    look      = get_look(state.command);
    const Touch_place     place     {region};
    const Hexagon_state   item      = hexagon_item(look.label, place);
    const Button_look     button_look = (is_armed || item.is_held) ? Button_look::selected : ((reason != nullptr) ? Button_look::disabled : Button_look::normal);
    const Button_colors   colors    = (state.command == Unit_command::disband) ? get_disband_colors(button_look) : get_group_colors(get_group(state.command), button_look);
    const Tile_look       tile_look = (is_armed || item.is_held) ? Tile_look::filled : ((reason != nullptr) ? Tile_look::blocked : Tile_look::possible);
    draw_tile_hexagon(m_selection_window.get_tile_renderer(), place, state.terrain_tile, tile_look, colors, 1.5f);

    const char* icon = look.icon;
    const char* text = look.label;
    if ((unit != nullptr) && (state.command == Unit_command::sentry) && control.get_orders().is_on_sentry(unit->id)) {
        icon = touch_icons::c_eye;
        text = "Wake Up";
    } else if ((unit != nullptr) && (state.command == Unit_command::change_mode)) {
        const bool is_diver = control.get_tiles()->get_unit_type(unit->type).battle_type == Battle_type::bit_underwater;
        if (unit->mode == Unit_mode::low) {
            icon = is_diver ? touch_icons::c_arrow_up_bold : touch_icons::c_eye;
            text = "Come Up";
        } else if (is_diver) {
            icon = touch_icons::c_arrow_down_bold;
            text = "Dive";
        }
    }
    const float height = place.get_size().y;
    if (state.terrain_tile.has_value()) { // the tile is the picture of what is built
        const bool   has_turns  = state.turns > 0;
        const ImVec4 text_color = (tile_look == Tile_look::blocked) ? blocked_tile_text_color : colors.text;
        tile_text(get_hexagon_line_place(place, has_turns ? 0.42f : 0.50f, 0.28f), 15.0f, text_color, text);
        if (has_turns) {
            std::array<char, 16> turns;
            *fmt::format_to_n(turns.data(), turns.size() - 1, "{} turn{}", state.turns, (state.turns == 1) ? "" : "s").out = '\0';
            tile_text(get_hexagon_line_place(place, 0.69f, 0.24f), 13.0f, text_color, turns.data());
        }
    } else {
        ImFont* const icon_font = m_imgui_renderer.material_design_font();
        if (icon_font != nullptr) {
            draw_icon(icon_font, ImVec2{place.get_center().x, place.min.y + (0.32f * height)}, 0.38f * height, colors.symbol, icon);
        }
        fitted_text(get_hexagon_line_place(place, 0.67f, 0.26f), 14.0f, ImVec2{0.5f, 0.5f}, colors.text, text);
    }
    if (!item.is_pressed) {
        return;
    }
    if (!m_game.is_commanding() || (reason == nullptr)) {
        give_command(state.command); // Game::run_order() goes back to now
    } else {
        m_game.get_control().cancel_aim();
        m_game.get_control().show_message(reason);
    }
}

void Touch_panel::give_command(const Unit_command command)
{
    Player_control& control = m_game.get_control();
    switch (command) {
        case Unit_command::none:        break;
        case Unit_command::sentry:      m_game.order_by_player([&control]() -> void { control.toggle_sentry_selected(); }); break;
        case Unit_command::disband:     m_game.order_by_player([this]() -> void { m_selection_window.ask_disband(); }); break;
        case Unit_command::capture:     m_game.order_by_player([&control]() -> void { control.capture_with_selected(std::string{}); }); break; // keeps its name
        case Unit_command::change_mode: m_game.order_by_player([&control]() -> void { control.toggle_mode_selected(); }); break;
        case Unit_command::load:        load_command(); break;
        case Unit_command::go_to:
        case Unit_command::unload:
        case Unit_command::fire:
        case Unit_command::demolish:    m_game.tap_order_mode(get_order_mode(command)); break;
        default:                        m_game.order_by_player([&control, command]() -> void { control.build_with_selected(get_building(command)); }); break;
    }
}

// With one unit to load there is nothing to choose
void Touch_panel::load_command()
{
    const Load_choice choice = m_selection_window.get_load_choice();
    if (choice.possible_count != 1) {
        m_game.tap_order_mode(Order_mode::load);
        return;
    }
    m_game.order_by_player(
        [this, unit = choice.unit]() -> void {
            Player_control&   control = m_game.get_control();
            const Unit* const carrier = control.get_selected_unit();
            if (carrier != nullptr) {
                control.load(carrier->id, unit);
            }
        }
    );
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
    const Player_control&    control     = m_game.get_control();
    const Player_view* const view        = control.get_view();
    const bool               is_own_turn = control.is_own_turn();
    const Touch_place        place       {region};
    const Touch_place        upper       {get_hexagon_line_place(place, 0.40f, 0.26f)};
    const Touch_place        lower       {get_hexagon_line_place(place, 0.68f, 0.26f)};
    if (is_own_turn) {
        const Button_colors colors = get_button_colors(Button_look::go);
        if (hexagon_button("End Turn", place, colors, get_button_colors(Button_look::selected), nullptr)) {
            end_turn();
        }
        const ImVec4& color = ImGui::IsItemActive() ? get_text_color() : colors.text;
        fitted_text(get_hexagon_line_place(place, 0.36f, 0.30f), 16.0f, ImVec2{0.5f, 0.5f}, color, "End");
        fitted_text(get_hexagon_line_place(place, 0.65f, 0.30f), 16.0f, ImVec2{0.5f, 0.5f}, color, "Turn");
        return;
    }
    const bool is_over = (view == nullptr) || !control.is_connected() || (view->winner != no_player);
    ImGui::BeginDisabled();
    static_cast<void>(hexagon_button("End Turn", place, Button_look::normal, nullptr));
    fitted_text(upper, 13.0f, ImVec2{0.5f, 0.5f}, get_text_color(), is_over ? "Game" : "Wait");
    fitted_text(lower, 13.0f, ImVec2{0.5f, 0.5f}, get_text_color(), is_over ? "over" : view->players[static_cast<std::size_t>(view->current_player)].name.c_str());
    ImGui::EndDisabled();
}

Touch_menu::Touch_menu(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows, const Touch_ui& touch_ui, erhe::imgui::Imgui_window& menu)
    : Imgui_window{imgui_renderer, imgui_windows, "Map Menu", "touch_menu"}
    , m_touch_ui  {touch_ui}
    , m_menu      {menu}
{
    clear_initial_placement();
    set_min_size(1.0f, 1.0f);
    hide_window();
}

// In front of the map, which keeps its place behind all others
auto Touch_menu::flags() -> ImGuiWindowFlags
{
    return (get_touch_window_flags() & ~ImGuiWindowFlags_NoBringToFrontOnFocus) | ImGuiWindowFlags_NoBackground;
}

void Touch_menu::on_begin()
{
    place_next_window(m_touch_ui.get_layout().menu_button);
}

auto Touch_menu::has_close_button() const -> bool
{
    return false;
}

auto Touch_menu::is_available() const -> bool
{
    return m_touch_ui.get_page() == nullptr;
}

void Touch_menu::imgui()
{
    const Touch_place place{m_touch_ui.get_layout().menu_button};
    if (hexagon_button("Menu", place, Button_look::normal, nullptr)) {
        m_menu.show_window();
    }
    const ImVec2 center      = place.get_center();
    const float  half_width  = dp(11.0f);
    const float  half_height = dp(1.5f);
    for (const float offset : {-7.0f, 0.0f, 7.0f}) {
        const float y = center.y + dp(offset);
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{center.x - half_width, y - half_height}, ImVec2{center.x + half_width, y + half_height}, ImGui::GetColorU32(get_text_color()));
    }
}

Touch_end_turn::Touch_end_turn(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows, Touch_panel& panel, const Touch_ui& touch_ui)
    : Imgui_window{imgui_renderer, imgui_windows, "Map End Turn", "touch_end_turn"}
    , m_panel     {panel}
    , m_touch_ui  {touch_ui}
{
    clear_initial_placement();
    set_min_size(1.0f, 1.0f);
    hide_window();
}

// In front of the map, as Touch_menu
auto Touch_end_turn::flags() -> ImGuiWindowFlags
{
    return (get_touch_window_flags() & ~ImGuiWindowFlags_NoBringToFrontOnFocus) | ImGuiWindowFlags_NoBackground;
}

void Touch_end_turn::on_begin()
{
    place_next_window(m_touch_ui.get_layout().end_turn);
}

auto Touch_end_turn::has_close_button() const -> bool
{
    return false;
}

auto Touch_end_turn::is_available() const -> bool
{
    return m_touch_ui.get_page() == nullptr;
}

void Touch_end_turn::imgui()
{
    m_panel.end_turn_imgui(m_touch_ui.get_layout().end_turn);
}

Touch_lists::Touch_lists(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows, Game& game, const Touch_ui& touch_ui)
    : Imgui_window{imgui_renderer, imgui_windows, "Lists", "touch_lists"}
    , m_game      {game}
    , m_touch_ui  {touch_ui}
{
    clear_initial_placement();
    set_min_size(1.0f, 1.0f);
    hide_window();
}

// In front of the map, as Touch_menu
auto Touch_lists::flags() -> ImGuiWindowFlags
{
    return get_touch_window_flags() & ~ImGuiWindowFlags_NoBringToFrontOnFocus;
}

void Touch_lists::on_begin()
{
    place_next_window(m_touch_ui.get_layout().lists_window);
}

auto Touch_lists::has_close_button() const -> bool
{
    return false;
}

auto Touch_lists::is_available() const -> bool
{
    return m_touch_ui.get_page() == nullptr;
}

void Touch_lists::imgui()
{
    const Touch_layout& layout = m_touch_ui.get_layout();
    ImGui::BeginDisabled(m_game.get_view_source().get_view() == nullptr);
    if (region_button("Units", layout.lists[0], Button_look::normal, "Units")) {
        m_game.get_units_window().show_window();
    }
    if (region_button("Cities", layout.lists[1], Button_look::normal, "Cities")) {
        m_game.get_cities_window().show_window();
    }
    ImGui::EndDisabled();
}

} // namespace power_deluxe
