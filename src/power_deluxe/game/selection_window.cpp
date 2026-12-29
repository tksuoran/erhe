#include "game/selection_window.hpp"
#include "game/product_combo.hpp"

#include "game/ui_style.hpp"
#include "combat.hpp"
#include "fuel_range.hpp"
#include "game_state.hpp"
#include "map_view_source.hpp"
#include "menu_window.hpp"
#include "player_control.hpp"
#include "rule_helpers.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "key_group.hpp"
#include "touch_icons.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace power_deluxe {

namespace {

constexpr int         image_scale   = 2;
constexpr const char* disband_popup = "Disband the unit?";

constexpr float button_width = 100.0f;

[[nodiscard]] auto is_touch() -> bool
{
    return get_ui_mode() == Ui_mode::touch;
}

// A column that is as wide as its texts can not wrap them
class Unwrapped_text
{
public:
    Unwrapped_text () { ImGui::PushTextWrapPos(-1.0f); }
    ~Unwrapped_text() { ImGui::PopTextWrapPos(); }

    Unwrapped_text(const Unwrapped_text&)                    = delete;
    auto operator=(const Unwrapped_text&) -> Unwrapped_text& = delete;
};

void copy_name(const std::string& name, std::array<char, max_name_length + 1>& out_buffer)
{
    const std::size_t length = std::min(name.size(), static_cast<std::size_t>(max_name_length));
    std::copy_n(name.begin(), length, out_buffer.begin());
    out_buffer[length] = '\0';
}

void value_row(const char* const label, const int value, const int max_value)
{
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    ImGui::Text("%d / %d", value, max_value);
}

}

Selection_window::Selection_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Player_control&              control,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer,
    const Fuel_range&            fuel_range
)
    : Imgui_window   {imgui_renderer, imgui_windows, "Selection", "selection"}
    , m_source       {&control}
    , m_control      {&control}
    , m_menu_window  {menu_window}
    , m_tile_renderer{tile_renderer}
    , m_fuel_range   {fuel_range}
{
    hide_window();
}

void Selection_window::set_source(Map_view_source& source, Player_control* const control)
{
    m_source         = &source;
    m_control        = control;
    m_is_name_edited = false;
    m_named_city     = no_unit_id;
    on_change();
}

auto Selection_window::get_tiles() const -> const Tiles&
{
    return *m_source->get_tiles();
}

auto Selection_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

void Selection_window::on_change()
{
    const Player_view* const view = m_source->get_view();
    const Unit* const        unit = m_source->get_selected_unit();
    if (is_touch()) {
        update_card();
        update_city_view();
    }
    if ((view == nullptr) || (m_control == nullptr)) {
        m_load_options.clear();
        m_capture_result = Command_result::not_on_city_terrain;
        m_mode_result    = Command_result::no_low_mode;
        m_is_besieged    = false;
        return;
    }
    const bool has_city = (unit != nullptr) && is_city(get_tiles(), *unit);
    update_city_name   (*view, has_city ? unit : nullptr);
    update_load_options(*view, has_city ? nullptr : unit);
    m_capture_result = ((unit != nullptr) && !has_city)
        ? m_control->check(Capture_command{.unit = unit->id})
        : Command_result::not_on_city_terrain;
    m_mode_result = (unit != nullptr)
        ? m_control->check(Set_mode_command{.unit = unit->id, .mode = (unit->mode == Unit_mode::low) ? Unit_mode::normal : Unit_mode::low})
        : Command_result::no_low_mode;
    const Game_state& state = m_control->get_known_state();
    m_is_besieged = (unit != nullptr) && has_own_city(get_tiles(), state, unit->player, unit->location) && is_besieged(get_tiles(), state, unit->player, unit->location);
    for (std::size_t i = 0; i < m_build_results.size(); ++i) {
        const Building building = get_buildings()[i].building;
        if (unit == nullptr) {
            m_build_results[i] = Command_result::unit_can_not_build;
        } else if (building == Building::demolition) {
            m_build_results[i] = check_demolition_near(get_tiles(), m_control->get_known_state(), *unit);
        } else {
            m_build_results[i] = check_build(get_tiles(), m_control->get_known_state(), *unit, building);
        }
    }
}

void Selection_window::update_city_name(const Player_view& view, const Unit* const city)
{
    const unit_id_t id = (city != nullptr) ? city->id : no_unit_id;
    if ((id == m_named_city) && m_is_name_edited) {
        return;
    }
    // Another unit was selected while the name was edited
    const Unit* const named_city = view.find_own_unit(m_named_city);
    if (m_is_name_edited && (named_city != nullptr)) {
        m_is_name_edited = false;
        m_control->rename_city(m_named_city, std::string{m_city_name.data()});
    }
    m_is_name_edited = false;
    m_named_city     = id;
    if (city != nullptr) {
        copy_name(city->name, m_city_name);
    }
}

void Selection_window::update_load_options(const Player_view& view, const Unit* const carrier)
{
    m_load_options.clear();
    if (carrier == nullptr) {
        return;
    }
    const Unit_type& carrier_type = get_tiles().get_unit_type(carrier->type);
    if ((carrier_type.cargo_space == 0) || (carrier->carrier != no_unit_id)) {
        return;
    }
    for (const Unit& unit : view.own_units) {
        const bool is_cargo_type = (get_tiles().get_unit_type(unit.type).move_type_bits & carrier_type.cargo_types) != 0u;
        const bool is_in_reach   = view.known_terrain.terrain.distance(unit.location, carrier->location) <= 1;
        if (is_cargo_type && is_in_reach && (unit.carrier == no_unit_id) && (unit.id != carrier->id)) {
            m_load_options.push_back(
                Load_option{.unit = unit.id, .result = m_control->check(Load_command{.carrier = carrier->id, .unit = unit.id})}
            );
        }
    }
}

void Selection_window::imgui()
{
    const Player_view* const             view     = m_source->get_view();
    if ((view != nullptr) && (m_control != nullptr)) {
        disband_popup_imgui(*m_control, *view);
    }
    const std::optional<Tile_coordinate> position = m_source->get_selected_hex();
    if ((view == nullptr) || !position.has_value()) {
        ImGui::TextDisabled("Click a hex to select it");
        return;
    }
    hex_imgui(*view, position.value());
    stack_imgui(*view, position.value());
    const Unit* const unit = m_source->get_selected_unit();
    if (unit == nullptr) {
        return;
    }
    if (is_city(get_tiles(), *unit)) {
        city_imgui(*view, *unit);
    } else {
        unit_imgui(*view, *unit);
    }
}

namespace {

template <typename... Arguments>
void print(Unit_card::Text& out_text, fmt::format_string<Arguments...> format, Arguments&&... arguments)
{
    *fmt::format_to_n(out_text.data(), out_text.size() - 1, format, std::forward<Arguments>(arguments)...).out = '\0';
}

// After what is there, with a comma
template <typename... Arguments>
void append(Unit_card::Text& out_text, fmt::format_string<Arguments...> format, Arguments&&... arguments)
{
    std::size_t       length    = std::strlen(out_text.data());
    const std::size_t last      = out_text.size() - 1;
    if ((length > 0) && ((length + 2) < last)) {
        out_text[length]     = ',';
        out_text[length + 1] = ' ';
        length += 2;
    }
    *fmt::format_to_n(out_text.data() + length, last - length, format, std::forward<Arguments>(arguments)...).out = '\0';
}

constexpr ImVec4 moves_color     {0.357f, 0.690f, 1.000f, 1.0f};
constexpr ImVec4 fuel_color      {0.780f, 0.620f, 0.920f, 1.0f};
constexpr ImVec4 ammunition_color{0.700f, 0.740f, 0.800f, 1.0f};

// A quarter or less is left
[[nodiscard]] auto is_low_value(const int value, const int max_value) -> bool
{
    return (4 * value) <= max_value;
}

}

void Selection_window::unit_info_imgui()
{
    const Player_view* const             view     = m_source->get_view();
    const std::optional<Tile_coordinate> position = m_source->get_selected_hex();
    unit_card_imgui(m_tile_renderer, m_card, Info_density::usual);
    if ((view == nullptr) || !position.has_value()) {
        ImGui::TextDisabled("Tap a unit or a city, or Next for the first unit that can still move.");
        return;
    }
    card_rows_imgui(*view, position.value());
    const Unit* const unit = m_source->get_selected_unit();
    if (unit == nullptr) {
        return;
    }
    if (is_city(get_tiles(), *unit)) {
        ImGui::TextDisabled("Its production is on the City tab.");
        return;
    }
    if ((m_control != nullptr) && m_control->get_orders().get_move_to(unit->id).has_value()) {
        ImGui::BeginDisabled(!m_control->is_connected());
        if (hexagon_text_button("Cancel Move", button_width)) {
            m_control->cancel_selected_orders();
        }
        ImGui::EndDisabled();
    }
    unit_values_imgui(*unit);
    fuel_imgui(*unit);
}

auto Selection_window::find_stack_place() const -> Stack_place
{
    Stack_place                          out;
    const Player_view* const             view     = m_source->get_view();
    const std::optional<Tile_coordinate> position = m_source->get_selected_hex();
    if ((view == nullptr) || !position.has_value()) {
        return out;
    }
    unit_id_t  first = no_unit_id;
    const auto visit = [&out, &first](const unit_id_t id, const unit_id_t shown) -> void {
        if (first == no_unit_id) {
            first = id;
        }
        if ((out.index >= 0) && (out.next == no_unit_id)) {
            out.next = id;
        }
        if (id == shown) {
            out.index = out.count;
        }
        ++out.count;
    };
    const Unit* const selected = m_source->get_selected_unit();
    for (const Unit& unit : view->own_units) {
        if ((unit.location == position.value()) && !is_city(get_tiles(), unit)) { // the City tab has the city
            visit(unit.id, (selected != nullptr) ? selected->id : no_unit_id);
        }
    }
    if ((out.count == 0) && (selected == nullptr)) {
        const Enemy_unit* const shown = find_shown_enemy(*view, position.value());
        out.is_enemy = true;
        for (const Enemy_unit& enemy : view->enemy_units) {
            if (enemy.location == position.value()) {
                visit(enemy.id, (shown != nullptr) ? shown->id : no_unit_id);
            }
        }
    }
    if (out.next == no_unit_id) {
        out.next = first;
    }
    return out;
}

void Selection_window::select_in_stack(const Stack_place& stack)
{
    if (stack.is_enemy) {
        m_shown_enemy = stack.next;
        update_card();
    } else {
        m_source->select_unit(stack.next);
    }
}

void Selection_window::compact_unit_info_imgui(ImFont* const icon_font)
{
    constexpr float button_size = 56.0f;
    constexpr float button_gap  = 4.0f;

    const Unit* const unit       = m_source->get_selected_unit();
    const Stack_place stack      = find_stack_place();
    const bool        has_stack  = (stack.count > 1) || ((stack.count == 1) && (stack.index < 0));
    const bool        has_cancel = (unit != nullptr) && (m_control != nullptr) && m_control->get_orders().get_move_to(unit->id).has_value();
    const int         count      = (has_stack ? 1 : 0) + (has_cancel ? 1 : 0);
    const ImVec2      corner     = ImGui::GetCursorScreenPos();
    float             right      = corner.x + ImGui::GetContentRegionAvail().x;
    unit_card_imgui(m_tile_renderer, m_card, Info_density::compact, static_cast<float>(count) * (button_size + button_gap));
    const auto button = [&corner, &right, icon_font](const char* const label, const Button_colors& colors, const char* const icon, const char* const text) -> bool {
        Touch_place place{Dp_rectangle{}};
        place.min = ImVec2{right - dp(button_size), corner.y};
        place.max = ImVec2{right, corner.y + dp(button_size)};
        right -= dp(button_size + button_gap);
        const bool is_pressed = hexagon_button(label, place, colors, get_button_colors(Button_look::selected), nullptr);
        if (icon_font != nullptr) {
            draw_icon(icon_font, ImVec2{place.get_center().x, place.min.y + (0.32f * place.get_size().y)}, 0.38f * place.get_size().y, colors.symbol, icon);
        }
        fitted_text(get_hexagon_line_place(place, 0.67f, 0.26f), 14.0f, ImVec2{0.5f, 0.5f}, colors.text, text);
        return is_pressed;
    };
    bool is_stack_pressed  = false;
    bool is_cancel_pressed = false;
    if (has_stack) {
        std::array<char, 16> text;
        if (stack.index < 0) {
            *fmt::format_to_n(text.data(), text.size() - 1, "{}", stack.count).out = '\0';
        } else {
            *fmt::format_to_n(text.data(), text.size() - 1, "{}/{}", stack.index + 1, stack.count).out = '\0';
        }
        is_stack_pressed = button("Next in Hex", get_group_colors(Key_group::choose, Button_look::normal), touch_icons::c_layers, text.data());
    }
    if (has_cancel) {
        ImGui::BeginDisabled(!m_control->is_connected());
        is_cancel_pressed = button("Cancel Move", get_group_colors(Key_group::orders, Button_look::normal), touch_icons::c_close, "Stop");
        ImGui::EndDisabled();
    }
    if (is_stack_pressed) { // both change the card
        select_in_stack(stack);
    } else if (is_cancel_pressed) {
        m_control->cancel_selected_orders();
    }
}

auto Selection_window::get_card() const -> const Unit_card&
{
    return m_card;
}

void Selection_window::update_card()
{
    m_card.clear();
    const Player_view* const             view     = m_source->get_view();
    const std::optional<Tile_coordinate> position = m_source->get_selected_hex();
    if ((view == nullptr) || !position.has_value()) {
        print(m_card.title, "Nothing selected");
        const int waiting_count = (m_control != nullptr) && m_control->is_own_turn() ? m_control->get_waiting_count() : 0;
        if (waiting_count > 0) {
            print(m_card.place, "{} unit{} can still act", waiting_count, (waiting_count == 1) ? "" : "s");
        }
        return;
    }
    const Unit* const       unit  = m_source->get_selected_unit();
    const Enemy_unit* const enemy = (unit == nullptr) ? find_shown_enemy(*view, position.value()) : nullptr;
    if (unit != nullptr) {
        set_own_card(*view, *unit, Waiting_count::shown, m_card);
    } else if (enemy != nullptr) {
        set_enemy_card(*view, *enemy, m_card);
    } else {
        set_hex_card(*view, position.value(), m_card);
    }
}

auto Selection_window::find_shown_enemy(const Player_view& view, const Tile_coordinate position) const -> const Enemy_unit*
{
    const Enemy_unit* first = nullptr;
    for (const Enemy_unit& enemy : view.enemy_units) {
        if (enemy.location != position) {
            continue;
        }
        if (enemy.id == m_shown_enemy) {
            return &enemy;
        }
        first = (first == nullptr) ? &enemy : first;
    }
    return first;
}

void Selection_window::set_hex_card(const Player_view& view, const Tile_coordinate position, Unit_card& card) const
{
    if (!view.known_terrain.is_known(position)) {
        print(card.title, "Not explored");
        print(card.place, "({}, {})", position.x, position.y);
        return;
    }
    const Terrain_type& terrain   = get_terrain_type_at(get_tiles(), view.known_terrain.terrain, position);
    const std::string&  city_name = view.get_city_name(position);
    print(card.title, "{}", city_name.empty() ? terrain.name : city_name);
    if (city_name.empty()) {
        print(card.place, "({}, {})", position.x, position.y);
    } else {
        print(card.place, "{} ({}, {})", terrain.name, position.x, position.y);
    }
    if (!view.is_visible(position)) {
        print(card.state, "Out of sight, as it was last seen");
    } else if ((terrain.city_size > 0) && !has_city_unit(get_tiles(), view, position)) {
        print(card.state, "A free city of size {}", terrain.city_size);
    }
}

void Selection_window::set_card_place(const Player_view& view, const Tile_coordinate position, Unit_card& card) const
{
    const std::string& city_name = view.get_city_name(position);
    if (!city_name.empty()) {
        print(card.place, "in {}", city_name);
    } else {
        print(card.place, "on {} ({}, {})", get_terrain_type_at(get_tiles(), view.known_terrain.terrain, position).name, position.x, position.y);
    }
}

void Selection_window::set_own_card(const Player_view& view, const Unit& unit, const Waiting_count count, Unit_card& card) const
{
    const Unit_type& type    = get_tiles().get_unit_type(unit.type);
    const bool       is_town = type.city_size > 0;
    card.has_image = true;
    card.image     = m_tile_renderer.get_single_unit_tile(get_tiles(), unit.player, unit.type, unit.mode);
    print(card.title, "{}", (is_town && !unit.name.empty()) ? unit.name : type.name);
    card.add_bar({.label = "HP", .value = unit.hit_points, .max_value = type.hit_points, .color = get_health_text_color(unit.hit_points, type.hit_points), .is_low = is_low_value(unit.hit_points, type.hit_points)});
    if (is_town) {
        print(card.place, "City of size {} ({}, {})", type.city_size, unit.location.x, unit.location.y);
    } else {
        card.add_bar({.label = "Moves", .value = unit.move_points, .max_value = get_mode_values(type, unit.mode).move_points, .color = moves_color});
        if (type.fuel > 0) {
            card.add_bar({.label = "Fuel", .value = unit.fuel, .max_value = type.fuel, .color = is_low_value(unit.fuel, type.fuel) ? warning_color : fuel_color, .is_low = is_low_value(unit.fuel, type.fuel)});
        }
        if (type.ranged_attack_ammo > 0) {
            const bool is_low = is_low_value(unit.ammunition, type.ranged_attack_ammo);
            card.add_bar({.label = "Ammo", .value = unit.ammunition, .max_value = type.ranged_attack_ammo, .color = is_low ? warning_color : ammunition_color, .is_low = is_low});
        }
        if (type.cargo_space > 0) {
            card.add_value({.label = "Cargo", .value = unit.cargo_used, .max_value = type.cargo_space});
        }
        if (type.ranged_attack_count_per_turn > 0) {
            card.add_value({.label = "Shots", .value = type.ranged_attack_count_per_turn - unit.shots_fired, .max_value = type.ranged_attack_count_per_turn});
        }
        const Unit* const carrier = view.find_own_unit(unit.carrier);
        if (carrier != nullptr) {
            print(card.place, "aboard the {}", get_tiles().get_unit_type(carrier->type).name);
        } else {
            set_card_place(view, unit.location, card);
        }
    }
    card.is_own_city = is_town;
    card.add_value({.label = "Defense", .value = unit.terrain_defense, .max_value = type.terrain_defense});
    if (!is_town) {
        card.add_value({.label = "Experience", .value = unit.experience, .max_value = std::nullopt});
    }
    if (m_control == nullptr) {
        return;
    }
    const int waiting_count = ((count == Waiting_count::shown) && m_control->is_own_turn()) ? m_control->get_waiting_count() : 0;
    if (waiting_count > 0) {
        append(card.place, "{} unit{} can act", waiting_count, (waiting_count == 1) ? "" : "s");
    }
    const Unit_orders&                   orders = m_control->get_orders();
    const std::optional<Tile_coordinate> target = orders.get_move_to(unit.id);
    if (unit.building != Building::none) {
        append(card.state, "Builds a {}, {} turn{} left", get_building_info(unit.building).name, unit.build_turns_left, (unit.build_turns_left == 1) ? "" : "s");
    }
    if (target.has_value()) {
        append(card.state, "On its way to ({}, {})", target.value().x, target.value().y);
    }
    if (orders.is_on_sentry(unit.id)) {
        append(card.state, "On sentry");
    } else if (orders.is_skipped(unit.id)) {
        append(card.state, "Skipped in this turn");
    }
    if (unit.mode == Unit_mode::low) {
        append(card.state, "Hidden, seen from {}", get_mode_values(type, Unit_mode::low).visible_from_range);
    }
    const Game_state& state = m_control->get_known_state();
    if (has_own_city(get_tiles(), state, unit.player, unit.location) && is_besieged(get_tiles(), state, unit.player, unit.location)) { // rule R23
        append(card.state, "Besieged: no repair");
        card.is_warning = true;
    }
}

void Selection_window::set_enemy_card(const Player_view& view, const Enemy_unit& enemy, Unit_card& card) const
{
    const Unit_type&   type      = get_tiles().get_unit_type(enemy.type);
    const std::string& city_name = view.get_city_name(enemy.location);
    const bool         is_town   = type.city_size > 0;
    card.has_image = true;
    card.image     = m_tile_renderer.get_single_unit_tile(get_tiles(), enemy.player, enemy.type, enemy.mode);
    print(card.title, "{}", (is_town && !city_name.empty()) ? city_name : type.name);
    if (enemy.hit_points.has_value()) {
        const int hit_points = enemy.hit_points.value();
        card.add_bar({.label = "HP", .value = hit_points, .max_value = type.hit_points, .color = get_health_text_color(hit_points, type.hit_points), .is_low = is_low_value(hit_points, type.hit_points)});
    }
    if (is_town) {
        print(card.place, "City of size {} ({}, {})", type.city_size, enemy.location.x, enemy.location.y);
    } else {
        set_card_place(view, enemy.location, card);
    }
    print(card.state, "Enemy, of {}", view.players[static_cast<std::size_t>(enemy.player)].name);
    card.is_warning = true;
    if (enemy.mode == Unit_mode::low) {
        append(card.state, "hidden");
    }
    if (!enemy.hit_points.has_value()) {
        append(card.state, "hit points not known");
    }
}

void Selection_window::own_card_row(const Unit& unit)
{
    const Unit_type&         type   = get_tiles().get_unit_type(unit.type);
    const bool               city   = type.city_size > 0;
    const Unit_orders* const orders = (m_control != nullptr) ? &m_control->get_orders() : nullptr;
    const char* const        state  =
        (orders == nullptr)                      ? ""          :
        orders->is_on_sentry(unit.id)            ? ", sentry"  :
        orders->get_move_to(unit.id).has_value() ? ", on its way" :
        orders->is_skipped(unit.id)              ? ", skipped" : "";
    Unit_card::Text detail;
    if (city) {
        print(detail, "{} of {} hp", unit.hit_points, type.hit_points);
    } else if (unit.carrier != no_unit_id) {
        print(detail, "{} of {} hp, aboard{}", unit.hit_points, type.hit_points, state);
    } else {
        print(detail, "{} of {} hp, {} of {} moves{}", unit.hit_points, type.hit_points, unit.move_points, get_mode_values(type, unit.mode).move_points, state);
    }
    constexpr float   cargo_indent = 16.0f;
    const unit_tile_t image        = m_tile_renderer.get_single_unit_tile(get_tiles(), unit.player, unit.type, unit.mode);
    const char* const name         = (city && !unit.name.empty()) ? unit.name.c_str() : type.name.c_str();
    ImGui::PushID(static_cast<int>(unit.id));
    if (unit_row_imgui(m_tile_renderer, image, name, detail.data(), (unit.carrier != no_unit_id) ? cargo_indent : 0.0f)) {
        m_source->select_unit(unit.id);
    }
    ImGui::PopID();
}

// The other units of the hex: the card has the selected one, or the enemy that is shown
void Selection_window::card_rows_imgui(const Player_view& view, const Tile_coordinate position)
{
    const auto is_here = [position](const auto& unit) -> bool { return unit.location == position; }; // cargo too
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{dp(8.0f), dp(4.0f)});
    const Unit* const selected    = m_source->get_selected_unit();
    const unit_id_t   selected_id = (selected != nullptr) ? selected->id : no_unit_id;
    const auto        cargo_rows  = [this, &view, selected_id](const unit_id_t carrier) -> void {
        for (const Unit& cargo : view.own_units) {
            if ((cargo.carrier == carrier) && (cargo.id != selected_id)) {
                own_card_row(cargo);
            }
        }
    };
    if (selected_id != no_unit_id) {
        cargo_rows(selected_id); // right below the card of its carrier
    }
    for (const Unit& unit : view.own_units) {
        if (is_here(unit) && (unit.carrier == no_unit_id) && (unit.id != selected_id)) {
            own_card_row(unit);
            cargo_rows(unit.id);
        }
    }
    if (std::count_if(view.enemy_units.begin(), view.enemy_units.end(), is_here) > 1) {
        const Enemy_unit* const shown  = find_shown_enemy(view, position);
        unit_id_t               tapped = no_unit_id;
        for (const Enemy_unit& enemy : view.enemy_units) {
            if (!is_here(enemy) || (&enemy == shown)) {
                continue;
            }
            const Unit_type& type = get_tiles().get_unit_type(enemy.type);
            Unit_card::Text  detail;
            if (enemy.hit_points.has_value()) {
                print(detail, "{} of {} hp{}", enemy.hit_points.value(), type.hit_points, (enemy.mode == Unit_mode::low) ? ", hidden" : "");
            } else {
                print(detail, "{}", (enemy.mode == Unit_mode::low) ? "hidden" : "enemy");
            }
            const unit_tile_t image = m_tile_renderer.get_single_unit_tile(get_tiles(), enemy.player, enemy.type, enemy.mode);
            ImGui::PushID(static_cast<int>(enemy.id));
            const std::string& city_name = view.get_city_name(position);
            const char* const  name      = ((type.city_size > 0) && !city_name.empty()) ? city_name.c_str() : type.name.c_str();
            if (unit_row_imgui(m_tile_renderer, image, name, detail.data(), 0.0f)) {
                tapped = enemy.id;
            }
            ImGui::PopID();
        }
        if (tapped != no_unit_id) {
            m_shown_enemy = tapped;
            update_card();
        }
    }
    ImGui::PopStyleVar();
}

void Selection_window::unit_values_imgui(const Unit& unit)
{
    const Unit_type& type = get_tiles().get_unit_type(unit.type);
    if (!ImGui::BeginTable("values", 2, ImGuiTableFlags_SizingFixedFit)) {
        return;
    }
    {
        const Unwrapped_text unwrapped_text;
        value_row("Terrain defense", unit.terrain_defense, type.terrain_defense);
        if (type.ranged_attack_count_per_turn > 0) {
            value_row("Shots", type.ranged_attack_count_per_turn - unit.shots_fired, type.ranged_attack_count_per_turn);
        }
        if (type.cargo_space > 0) {
            value_row("Cargo space used", unit.cargo_used, type.cargo_space);
            value_row("Loads in this turn", unit.loading_count, type.cargo_load_count_per_turn);
        }
        ImGui::TableNextColumn();
        ImGui::TextDisabled("Experience");
        ImGui::TableNextColumn();
        ImGui::Text("%d", unit.experience);
    }
    ImGui::EndTable();
}

void Selection_window::load_choice_imgui()
{
    const Player_view* const view    = m_source->get_view();
    const Unit* const        carrier = m_source->get_selected_unit();
    if ((view == nullptr) || (carrier == nullptr) || (m_control == nullptr)) {
        return;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{dp(8.0f), dp(4.0f)});
    unit_id_t loaded = no_unit_id; // the command changes the options
    for (const Load_option& option : m_load_options) {
        const Unit* const unit = view->find_own_unit(option.unit);
        if (unit == nullptr) {
            continue;
        }
        const Unit_type& type = get_tiles().get_unit_type(unit->type);
        Unit_card::Text  detail;
        if (option.result == Command_result::ok) {
            print(detail, "{} of {} hp, {}", unit->hit_points, type.hit_points, (unit->location == carrier->location) ? "in this hex" : "beside it");
        } else {
            print(detail, "{}", c_str(option.result));
        }
        ImGui::PushID(static_cast<int>(unit->id));
        ImGui::BeginDisabled(option.result != Command_result::ok); // its second line tells why
        if (unit_row_imgui(m_tile_renderer, m_tile_renderer.get_single_unit_tile(get_tiles(), unit->player, unit->type, unit->mode), type.name.c_str(), detail.data(), 0.0f)) {
            loaded = unit->id;
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    if (loaded != no_unit_id) {
        m_control->load(carrier->id, loaded);
    }
}

void Selection_window::questions_imgui()
{
    const Player_view* const view = m_source->get_view();
    if ((view != nullptr) && (m_control != nullptr)) {
        disband_popup_imgui(*m_control, *view);
    }
}

auto Selection_window::get_load_choice() const -> Load_choice
{
    Load_choice choice{.refusal = Command_result::not_cargo_of_carrier};
    for (const Load_option& option : m_load_options) {
        if (option.result == Command_result::ok) {
            choice.unit = option.unit;
            ++choice.possible_count;
        } else if (choice.refusal == Command_result::not_cargo_of_carrier) {
            choice.refusal = option.result;
        }
    }
    choice.has_options = !m_load_options.empty();
    return choice;
}

auto Selection_window::get_capture_result() const -> Command_result
{
    return m_capture_result;
}

auto Selection_window::get_mode_result() const -> Command_result
{
    return m_mode_result;
}

auto Selection_window::get_build_result(const Building building) const -> Command_result
{
    return m_build_results[static_cast<std::size_t>(building) - 1]; // in the order of Building, without none
}

void Selection_window::draw_unit(const Unit& unit, const ImVec2 center, const float height)
{
    m_tile_renderer.draw_unit_tile(m_tile_renderer.get_single_unit_tile(get_tiles(), unit.player, unit.type, unit.mode), glm::vec2{center.x, center.y}, height);
}

void Selection_window::ask_disband()
{
    const Unit* const unit = m_source->get_selected_unit();
    if (unit != nullptr) {
        m_disbanding_unit     = unit->id;
        m_opens_disband_popup = true;
    }
}

auto Selection_window::get_selected_city() const -> const Unit*
{
    const Unit* const unit = m_source->get_selected_unit();
    return ((unit != nullptr) && (m_source->get_view() != nullptr) && is_city(get_tiles(), *unit)) ? unit : nullptr;
}

auto Selection_window::get_tile_renderer() -> Tile_renderer&
{
    return m_tile_renderer;
}

auto Selection_window::get_city_view() const -> const City_view&
{
    return m_city_view;
}

// The own city of the selected hex, else what the player knows of a city there
void Selection_window::update_city_view()
{
    City_view& out = m_city_view;
    out.clear();
    const Player_view* const             view     = m_source->get_view();
    const std::optional<Tile_coordinate> position = m_source->get_selected_hex();
    if (view == nullptr) {
        return;
    }
    for (const Unit& unit : view->own_units) {
        if (!is_city(get_tiles(), unit)) {
            continue;
        }
        out.has_own_cities = true;
        if ((out.idle_city == no_unit_id) && is_idle_city(get_tiles(), unit)) {
            out.idle_city = unit.id;
            print(out.idle_label, "Idle City: {}", unit.name.empty() ? get_tiles().get_unit_type(unit.type).name : unit.name);
        }
        if (position.has_value() && (unit.location == position.value())) {
            set_own_city_view(*view, unit);
        }
    }
    if (out.has_card || !position.has_value() || !view->known_terrain.is_known(position.value())) {
        return;
    }
    for (const Enemy_unit& enemy : view->enemy_units) {
        if ((enemy.location == position.value()) && (get_tiles().get_unit_type(enemy.type).city_size > 0)) {
            set_enemy_card(*view, enemy, out.card);
            out.has_card = true;
            return;
        }
    }
    if (get_terrain_type_at(get_tiles(), view->known_terrain.terrain, position.value()).city_size > 0) {
        set_hex_card(*view, position.value(), out.card);
        out.has_card = true;
    }
}

void Selection_window::set_own_city_view(const Player_view& view, const Unit& city)
{
    City_view& out = m_city_view;
    out.city     = city.id;
    out.has_card = true;
    set_own_card(view, city, Waiting_count::left_out, out.card);
    format_fields(view, city, out.fields);
    print(out.defense, "Terrain defense {} of {}", city.terrain_defense, get_tiles().get_unit_type(city.type).terrain_defense);

    const int pause = city.pause_turns_left;
    out.pause_turns_left = pause;
    if (city.production == Unit_none) {
        if (pause > 0) {
            print(out.makes, "Pauses for {} turn{}", pause, (pause == 1) ? "" : "s");
        } else {
            print(out.makes, "The city makes nothing");
        }
    } else {
        const int time      = get_production_time(get_tiles(), view.known_terrain.terrain, city, city.production, view.parameters.production_factor);
        const int remaining = std::max(1, time - city.production_progress);
        out.has_product_image = true;
        out.product_image     = m_tile_renderer.get_single_unit_tile(city.player, city.production);
        out.progress          = city.production_progress;
        out.time              = time;
        print(out.makes, "Makes {}", get_tiles().get_unit_type(city.production).name);
        if (pause > 0) {
            print(out.ready, "Pauses {} turn{}, then ready in {}", pause, (pause == 1) ? "" : "s", remaining);
        } else {
            print(out.ready, "Ready in {} turn{}, {} of {} done", remaining, (remaining == 1) ? "" : "s", city.production_progress, time);
        }
    }

    get_product_states(view, get_tiles(), city, out.products);
}

void Selection_window::format_fields(const Player_view& view, const Unit& city, Unit_card::Text& out_text) const
{
    const Map& map         = view.known_terrain.terrain;
    const int  field_count = count_city_fields(get_tiles(), map, city.location);
    if (city.production == Unit_none) {
        print(out_text, "Fields {} of {}", field_count, max_city_field_count);
    } else {
        const int factor         = view.parameters.production_factor;
        const int time           = get_production_time(get_tiles(), map, city, city.production, factor);
        const int without_fields = get_production_time(get_tiles(), city.type, city.production, factor, 0);
        print(out_text, "Fields {} of {}: {} turn{} instead of {}", field_count, max_city_field_count, time, (time == 1) ? "" : "s", without_fields);
    }
}

void Selection_window::hex_imgui(const Player_view& view, const Tile_coordinate position)
{
    if (!view.known_terrain.is_known(position)) {
        ImGui::Text("Not explored (%d, %d)", position.x, position.y);
        return;
    }
    const terrain_tile_t terrain_tile = view.known_terrain.terrain.get_terrain_tile(position);
    const Terrain_type&  terrain      = get_tiles().get_terrain_type(get_tiles().get_terrain_from_tile(terrain_tile));
    m_tile_renderer.terrain_image(terrain_tile, image_scale);
    ImGui::SameLine();
    ImGui::Text("%s (%d, %d)", terrain.name.c_str(), position.x, position.y);
    const std::string& city_name = view.get_city_name(position);
    if (!city_name.empty()) {
        ImGui::TextUnformatted(city_name.c_str());
    }
    if (!view.is_visible(position)) {
        ImGui::TextDisabled("Out of sight, as it was last seen");
        return;
    }
    if ((terrain.city_size > 0) && !has_city_unit(get_tiles(), view, position)) {
        ImGui::TextColored(new_color, "A free city of size %d", terrain.city_size);
    }
}

void Selection_window::own_unit_row(const Unit& unit)
{
    const Unit_type&   unit_type = get_tiles().get_unit_type(unit.type);
    const bool         city      = unit_type.city_size > 0;
    const float        indent    = (unit.carrier != no_unit_id) ? scaled(20.0f) : 0.0f;
    ImGui::PushID(static_cast<int>(unit.id));
    if (indent > 0.0f) {
        ImGui::Indent(indent);
    }
    begin_row_image(Tile_renderer::get_image_size(image_scale).y);
    m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(get_tiles(), unit.player, unit.type, unit.mode), image_scale);
    end_row_image();

    std::array<char, 96> label;
    const char* const name = (city && !unit.name.empty()) ? unit.name.c_str() : unit_type.name.c_str();
    *fmt::format_to_n(label.data(), label.size() - 1, "{}", name).out = '\0';
    const Unit* const selected_unit = m_source->get_selected_unit();
    if (row_selectable(label.data(), (selected_unit != nullptr) && (selected_unit->id == unit.id))) {
        m_source->select_unit(unit.id);
    }
    const Unit_orders* const orders = (m_control != nullptr) ? &m_control->get_orders() : nullptr;
    const char* const        state  =
        (orders == nullptr)                      ? ""       :
        orders->is_on_sentry(unit.id)            ? "sentry" :
        orders->get_move_to(unit.id).has_value() ? "moving" :
        orders->is_skipped(unit.id)              ? "skip"   : "";
    same_line_at(scaled(150.0f));
    if (city) {
        ImGui::TextDisabled("hp %d", unit.hit_points);
    } else if (unit_type.fuel > 0) {
        ImGui::TextDisabled("hp %d  mp %d  fu %d  %s", unit.hit_points, unit.move_points, unit.fuel, state);
        ImGui::SetItemTooltip("Fuel %d of %d", unit.fuel, unit_type.fuel);
    } else {
        ImGui::TextDisabled("hp %d  mp %d  %s", unit.hit_points, unit.move_points, state);
    }
    if (indent > 0.0f) {
        ImGui::Unindent(indent);
    }
    ImGui::PopID();
}

void Selection_window::stack_imgui(const Player_view& view, const Tile_coordinate position)
{
    const std::vector<Unit>::const_iterator first = std::find_if(
        view.own_units.begin(),
        view.own_units.end(),
        [position](const Unit& unit) -> bool { return unit.location == position; }
    );
    if ((view.player == no_player) && (first != view.own_units.end())) { // all in a hex have the same owner
        std::array<char, 96> title;
        *fmt::format_to_n(title.data(), title.size() - 1, "Units of {}", view.players[first->player].name).out = '\0';
        ImGui::SeparatorText(title.data());
    } else {
        ImGui::SeparatorText("Units");
    }
    bool is_empty = true;
    for (const Unit& unit : view.own_units) {
        if ((unit.location != position) || (unit.carrier != no_unit_id)) {
            continue;
        }
        is_empty = false;
        own_unit_row(unit);
        for (const Unit& cargo : view.own_units) {
            if (cargo.carrier == unit.id) {
                own_unit_row(cargo);
            }
        }
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        if (unit.location != position) {
            continue;
        }
        is_empty = false;
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(get_tiles(), unit.player, unit.type, unit.mode), image_scale);
        ImGui::SameLine();
        ImGui::TextColored(bad_color, "%s of %s", get_tiles().get_unit_type(unit.type).name.c_str(), view.players[unit.player].name.c_str());
        if (unit.hit_points.has_value()) {
            ImGui::SameLine();
            ImGui::TextDisabled("hp %d of %d", unit.hit_points.value(), get_tiles().get_unit_type(unit.type).hit_points);
        }
    }
    if (is_empty) {
        ImGui::TextDisabled("None");
    }
}

void Selection_window::city_imgui(const Player_view& view, const Unit& city)
{
    const Unit_type& city_type = get_tiles().get_unit_type(city.type);
    ImGui::SeparatorText("City");
    if (m_control != nullptr) {
        city_name_imgui(*m_control, city);
    } else if (!city.name.empty()) {
        ImGui::TextUnformatted(city.name.c_str());
    }
    ImGui::Text("Size %d", city_type.city_size);
    city_fields_imgui(view, city);
    city_condition_imgui(city);
    besieged_imgui();
    production_imgui(view, city);
}

void Selection_window::city_condition_imgui(const Unit& city)
{
    const Unit_type& city_type = get_tiles().get_unit_type(city.type);
    if (ImGui::BeginTable("city", 2, ImGuiTableFlags_SizingFixedFit)) {
        const Unwrapped_text unwrapped_text;
        value_row("Hit points",      city.hit_points,      city_type.hit_points);
        value_row("Terrain defense", city.terrain_defense, city_type.terrain_defense);
        ImGui::EndTable();
    }
}

void Selection_window::city_name_imgui(Player_control& control, const Unit& city)
{
    ImGui::BeginDisabled(!control.is_own_turn());
    ImGui::SetNextItemWidth(get_field_width(200.0f));
    if (ImGui::InputText("Name", m_city_name.data(), m_city_name.size())) {
        m_is_name_edited = true;
    }
    if (ImGui::IsItemDeactivated()) {
        if (m_is_name_edited && ImGui::IsItemDeactivatedAfterEdit()) {
            control.rename_city(city.id, std::string{m_city_name.data()});
        }
        m_is_name_edited = false;
    }
    ImGui::SetItemTooltip("Type another name to rename the city. The others see it when they see the city");
    ImGui::EndDisabled();
}

// Rule R23
void Selection_window::besieged_imgui()
{
    if (m_is_besieged) {
        ImGui::TextColored(warning_color, "Besieged: no repair");
        ImGui::SetItemTooltip("An enemy ground unit or ship stands next to the city. Until it is gone, the city and the units in it get no hit points back");
    }
}

// Rule R24
void Selection_window::city_fields_imgui(const Player_view& view, const Unit& city)
{
    Unit_card::Text text;
    format_fields(view, city, text);
    ImGui::TextUnformatted(text.data());
    ImGui::SetItemTooltip(
        "Each field at most %d hexes from the city, up to %d of them, makes it produce as if it were half a size bigger. Engineers build fields.",
        city_field_distance, max_city_field_count
    );
}

void Selection_window::production_imgui(const Player_view& view, const Unit& city)
{
    const bool is_idle = city.production == Unit_none;
    ImGui::SeparatorText("Production");
    if (m_control != nullptr) {
        product_combo(*m_control, view, get_tiles(), m_tile_renderer, city, "Product", "Product", scaled(200.0f));
    } else if (!is_idle) {
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(city.player, city.production), image_scale);
        ImGui::SameLine();
        ImGui::TextUnformatted(get_tiles().get_unit_type(city.production).name.c_str());
    }
    pause_imgui(city);
    progress_imgui(view, city);
}

// Rule R29
void Selection_window::pause_imgui(const Unit& city)
{
    if (m_control == nullptr) {
        return;
    }
    ImGui::BeginDisabled(!m_control->is_own_turn());
    for (int turns = 1; turns <= max_pause_turn_count; ++turns) {
        const bool is_current = city.pause_turns_left == turns;
        std::array<char, 16> label;
        *fmt::format_to_n(label.data(), label.size() - 1, "Pause {}", turns).out = '\0';
        if (turns > 1) {
            ImGui::SameLine();
        }
        if (is_current) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }
        if (ImGui::Button(label.data())) {
            m_control->pause_city(city.id, is_current ? 0 : turns);
        }
        if (is_current) {
            ImGui::PopStyleColor();
        }
        ImGui::SetItemTooltip("The city makes nothing for %d turn%s and is repaired. It keeps its product and the progress. Again: no pause.", turns, (turns == 1) ? "" : "s");
    }
    ImGui::EndDisabled();
}

void Selection_window::progress_imgui(const Player_view& view, const Unit& city)
{
    const int pause = city.pause_turns_left;
    if (pause > 0) {
        ImGui::Text("Pauses for %d turn%s", pause, (pause == 1) ? "" : "s");
    }
    if (city.production == Unit_none) {
        if (pause == 0) {
            ImGui::TextColored(warning_color, "The city produces nothing");
        }
        return;
    }
    const int factor    = view.parameters.production_factor;
    const int time      = get_production_time(get_tiles(), view.known_terrain.terrain, city, city.production, factor);
    const int remaining = std::max(1, time - city.production_progress) + pause;
    std::array<char, 32> overlay;
    *fmt::format_to_n(overlay.data(), overlay.size() - 1, "{} / {} turn{}", city.production_progress, time, (time == 1) ? "" : "s").out = '\0';
    ImGui::ProgressBar(static_cast<float>(city.production_progress) / static_cast<float>(std::max(1, time)), ImVec2{-1.0f, 0.0f}, overlay.data());
    ImGui::Text("Ready in %d turn%s", remaining, (remaining == 1) ? "" : "s");
}

void Selection_window::unit_imgui(const Player_view& view, const Unit& unit)
{
    const Unit_type& unit_type = get_tiles().get_unit_type(unit.type);
    if (m_control != nullptr) {
        ImGui::SeparatorText(unit_type.name.c_str());
        orders_imgui(*m_control, unit);
        mode_imgui(*m_control, unit);
        building_imgui(*m_control, unit);
        odds_imgui(*m_control, unit);
        capture_imgui(*m_control, unit);
    }
    cargo_imgui(view, unit);
    fuel_imgui(unit);
    condition_imgui(unit);
    besieged_imgui();
    strength_imgui(unit.type);
}

void Selection_window::condition_imgui(const Unit& unit)
{
    const Unit_type& unit_type = get_tiles().get_unit_type(unit.type);
    ImGui::SeparatorText("Condition");
    if (ImGui::BeginTable("unit", 2, ImGuiTableFlags_SizingFixedFit)) {
        const Unwrapped_text unwrapped_text;
        value_row("Hit points",      unit.hit_points,      unit_type.hit_points);
        value_row("Move points",     unit.move_points,     get_mode_values(unit_type, unit.mode).move_points);
        value_row("Terrain defense", unit.terrain_defense, unit_type.terrain_defense);
        if (unit_type.fuel > 0) {
            value_row("Fuel", unit.fuel, unit_type.fuel);
        }
        if (unit_type.ranged_attack_count_per_turn > 0) {
            value_row("Shots", unit_type.ranged_attack_count_per_turn - unit.shots_fired, unit_type.ranged_attack_count_per_turn);
        }
        if (unit_type.ranged_attack_ammo > 0) {
            value_row("Ammunition", unit.ammunition, unit_type.ranged_attack_ammo);
        }
        ImGui::TableNextColumn();
        ImGui::TextDisabled("Experience");
        ImGui::TableNextColumn();
        ImGui::Text("%d", unit.experience);
        ImGui::EndTable();
    }
}

// What the borders on the map are
void Selection_window::fuel_imgui(const Unit& unit)
{
    if (m_fuel_range.get_unit() != unit.id) {
        return;
    }
    const bool has_way_back = m_fuel_range.get_return_count() > 0;
    ImGui::TextColored(fuel_reach_text_color, "Orange line: as far as its fuel goes");
    ImGui::SetItemTooltip("%d hexes, by its ways over explored terrain. Options in the View menu", m_fuel_range.get_reach_count());
    ImGui::TextColored(fuel_return_text_color, "%s", has_way_back ? "Blue line: from here it comes back to fuel" : "No fuel for the way back to a city");
    ImGui::SetItemTooltip("%d hexes, from where the fuel that is left brings it to an own city or an own carrier with room", m_fuel_range.get_return_count());
}

void Selection_window::odds_imgui(const Player_control& control, const Unit& unit)
{
    const Attack_odds* const odds = control.get_attack_odds();
    if ((odds == nullptr) || (odds->unit != unit.id)) {
        return;
    }
    const Odds_tone tone  = get_tone(*odds);
    const ImVec4    color = (tone == Odds_tone::good) ? good_color : ((tone == Odds_tone::bad) ? bad_color : ImGui::GetStyleColorVec4(ImGuiCol_Text));
    ImGui::SeparatorText((odds->duel.kind == Attack_kind::ranged) ? "Odds of a shot" : "Attack odds");
    ImGui::Text("On the enemy at (%d, %d)", odds->target.x, odds->target.y);
    if (!is_touch()) { // which has no oracle
        ImGui::SameLine();
        if (ImGui::SmallButton("Open in Oracle")) {
            m_menu_window.show_battle_oracle(odds->duel);
        }
        ImGui::SetItemTooltip("The attacker and the strongest enemy of the hex, with what is assumed of it");
    }
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("%s", odds->chance_text.c_str());
    ImGui::PopStyleColor();
    for (const std::string* const text : {&odds->left_text, &odds->loss_text, &odds->shots_text}) {
        if (!text->empty()) {
            ImGui::TextWrapped("%s", text->c_str());
        }
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", odds->assumption_text.c_str());
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
    for (const std::string& note : odds->notes) {
        ImGui::TextWrapped("%s", note.c_str());
    }
    ImGui::PopStyleColor();
}

void Selection_window::strength_imgui(const unit_t type)
{
    constexpr std::array<const char*, 4> targets{"Air", "Ground", "Sea", "Sub"}; // in the order of Battle_type

    const Unit_type& unit_type = get_tiles().get_unit_type(type);
    if (!ImGui::BeginTable("strength", 5, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    const Unwrapped_text unwrapped_text;
    ImGui::TableNextColumn();
    for (const char* const target : targets) {
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", target);
    }
    ImGui::TableNextColumn();
    ImGui::TextDisabled("Attack");
    for (const int value : unit_type.attack) {
        ImGui::TableNextColumn();
        ImGui::Text("%d", value);
    }
    ImGui::TableNextColumn();
    ImGui::TextDisabled("Defense");
    for (const int value : unit_type.defense) {
        ImGui::TableNextColumn();
        ImGui::Text("%d", value);
    }
    ImGui::EndTable();
}

void Selection_window::move_to_imgui(Player_control& control, const Unit& unit)
{
    const std::optional<Tile_coordinate> target = control.get_orders().get_move_to(unit.id);
    if (target.has_value()) {
        ImGui::TextColored(waiting_color, "On its way to (%d, %d)", target.value().x, target.value().y);
        ImGui::SameLine();
        ImGui::BeginDisabled(!control.is_connected());
        if (small_button("Cancel")) {
            control.cancel_selected_orders();
        }
        ImGui::EndDisabled();
    }
}

void Selection_window::orders_imgui(Player_control& control, const Unit& unit)
{
    const Unit_orders& orders = control.get_orders();
    move_to_imgui(control, unit);
    ImGui::BeginDisabled(!control.is_own_turn());
    if (sized_button("Skip", button_width)) {
        control.skip_selected();
    }
    ImGui::SetItemTooltip("Passes over this unit for the rest of the turn (Space)");
    ImGui::SameLine();
    if (sized_button(orders.is_on_sentry(unit.id) ? "Wake Up" : "Sentry", button_width)) {
        control.toggle_sentry_selected();
    }
    ImGui::SetItemTooltip("Passes over this unit until it wakes up (F)");
    ImGui::SameLine();
    disband_imgui(unit);
    ImGui::EndDisabled();
}

void Selection_window::disband_imgui(const Unit& unit)
{
    if (sized_button("Disband", button_width)) {
        m_disbanding_unit     = unit.id;
        m_opens_disband_popup = true; // the popup belongs to the window, whatever is selected
    }
    ImGui::SetItemTooltip("Give the unit up for good");
}

// Rule R16, for a type that has both modes
void Selection_window::mode_imgui(Player_control& control, const Unit& unit)
{
    const Unit_type& unit_type = get_tiles().get_unit_type(unit.type);
    if (!has_low_mode(unit_type)) {
        return;
    }
    const bool        is_low    = unit.mode == Unit_mode::low;
    const bool        is_diver  = unit_type.battle_type == Battle_type::bit_underwater;
    const Mode_values low       = get_mode_values(unit_type, Unit_mode::low);
    ImGui::BeginDisabled(m_mode_result != Command_result::ok);
    const bool is_pressed = sized_button(is_low ? "Come Up" : (is_diver ? "Dive" : "Hide"), button_width);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (m_mode_result != Command_result::ok) {
            ImGui::SetTooltip("%s", c_str(m_mode_result));
        } else if (is_low) {
            ImGui::SetTooltip(
                "Now attack x %.1f, defense x %.1f. Lost move points do not come back this turn (H)",
                0.1 * unit_type.stealth_attack, 0.1 * unit_type.stealth_defense
            );
        } else {
            ImGui::SetTooltip(
                "Then it is seen from %d, sees %d, has %d move points, attack x %.1f, defense x %.1f (H)",
                low.visible_from_range, low.vision_range, low.move_points, 0.1 * unit_type.stealth_attack, 0.1 * unit_type.stealth_defense
            );
        }
    }
    if (is_low) {
        ImGui::SameLine();
        ImGui::TextColored(waiting_color, "Hidden, seen from %d", low.visible_from_range);
    }
    if (is_pressed) {
        control.toggle_mode_selected();
    }
}

// Rule R17, for a type that can build
void Selection_window::building_imgui(Player_control& control, const Unit& unit)
{
    constexpr std::array<const char*, building_count> labels{"Plain", "Road", "Field", "Fortress", "Bridge", "Demolish"}; // in the order of Building
    constexpr std::array<char, building_count>        keys  {'P', 'R', 'C', 'T', 'B', 'M'};

    const Unit_type&    unit_type = get_tiles().get_unit_type(unit.type);
    const Terrain_type& terrain   = get_terrain_type_at(get_tiles(), m_source->get_view()->known_terrain.terrain, unit.location);
    if (unit.building != Building::none) {
        ImGui::TextColored(
            waiting_color, "Builds a %s, %d turn%s left", get_building_info(unit.building).name, unit.build_turns_left, (unit.build_turns_left == 1) ? "" : "s"
        );
    }
    int button_count = 0;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const Building building = get_buildings()[i].building;
        if (!can_build(unit_type, building)) {
            continue;
        }
        const int            turns = get_build_turns(unit_type, building, terrain);
        std::array<char, 48> label;
        *fmt::format_to_n(label.data(), label.size() - 1, "{} {}", labels[i], (turns > 0) ? fmt::format("({})", turns) : std::string{"(now)"}).out = '\0';
        constexpr int button_row_count = 3;
        if ((button_count++ % button_row_count) != 0) {
            same_line_for_sized_button(label.data(), button_width);
        }
        ImGui::BeginDisabled(!control.is_own_turn() || (m_build_results[i] != Command_result::ok));
        const bool is_pressed = sized_button(label.data(), button_width);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (m_build_results[i] != Command_result::ok) {
                ImGui::SetTooltip("%s", c_str(m_build_results[i]));
            } else if (building == Building::demolition) {
                ImGui::SetTooltip("Breaks the road, field or plain of this hex or a neighbor hex at once, and turns a fortress into plain; a click on the map names the hex (%c)", keys[i]);
            } else if (turns > 0) {
                ImGui::SetTooltip("Builds a %s in this hex in %d turn%s, if it stays and does nothing else (%c)", get_buildings()[i].name, turns, (turns == 1) ? "" : "s", keys[i]);
            } else {
                ImGui::SetTooltip("Builds a %s in this hex at once (%c)", get_buildings()[i].name, keys[i]);
            }
        }
        if (is_pressed && (building == Building::demolition)) {
            control.begin_demolition_selected();
        } else if (is_pressed) {
            control.build_with_selected(building);
        }
    }
}

void Selection_window::disband_popup_imgui(Player_control& control, const Player_view& view)
{
    if (m_opens_disband_popup) {
        m_opens_disband_popup = false;
        ImGui::OpenPopup(disband_popup);
    }
    if (!begin_question(disband_popup)) {
        return;
    }
    const Unit* const unit = view.find_own_unit(m_disbanding_unit);
    if ((unit == nullptr) || !control.is_own_turn()) { // the question is over
        ImGui::CloseCurrentPopup();
        end_question();
        return;
    }
    m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(get_tiles(), unit->player, unit->type, unit->mode), image_scale);
    ImGui::SameLine();
    ImGui::Text("The %s is removed for good%s.", get_tiles().get_unit_type(unit->type).name.c_str(), (unit->cargo_used > 0) ? ", with all that it carries" : "");
    if (question_button("Disband Unit")) {
        control.disband(unit->id);
        ImGui::CloseCurrentPopup();
    }
    same_line_for_question_button("Keep Unit");
    if (question_button("Keep Unit")) {
        ImGui::CloseCurrentPopup();
    }
    end_question();
}

void Selection_window::capture_imgui(Player_control& control, const Unit& unit)
{
    const bool is_possible_here =
        (m_capture_result != Command_result::not_on_city_terrain) &&
        (m_capture_result != Command_result::city_already_here) &&
        (m_capture_result != Command_result::unit_can_not_capture) &&
        (m_capture_result != Command_result::not_current_player) &&
        (m_capture_result != Command_result::game_over);
    if (!is_possible_here) {
        return;
    }
    ImGui::SeparatorText("Free City");
    if (m_capture_result != Command_result::ok) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_color);
        ImGui::TextWrapped("%s", c_str(m_capture_result));
        ImGui::PopStyleColor();
        return;
    }
    ImGui::SetNextItemWidth(get_field_width(200.0f));
    ImGui::InputTextWithHint("City Name", m_source->get_view()->get_city_name(unit.location).c_str(), m_captured_city_name.data(), m_captured_city_name.size());
    ImGui::SetItemTooltip("Empty: the city keeps its name. It can be renamed later too");
    if (ImGui::Button("Capture City")) {
        control.capture_with_selected(std::string{m_captured_city_name.data()});
        m_captured_city_name[0] = '\0';
    }
    ImGui::SetItemTooltip("%s becomes the city", get_tiles().get_unit_type(unit.type).name.c_str());
}

void Selection_window::cargo_imgui(const Player_view& view, const Unit& unit)
{
    const bool can_load = (unit.carrier == no_unit_id) && (get_tiles().get_unit_type(unit.type).cargo_space > 0);
    cargo_space_imgui(view, unit);
    if (can_load && (m_control != nullptr)) {
        load_imgui(*m_control, view, unit);
    }
}

void Selection_window::cargo_space_imgui(const Player_view& view, const Unit& unit)
{
    if (unit.carrier != no_unit_id) {
        const Unit* const carrier = view.find_own_unit(unit.carrier);
        ImGui::SeparatorText("Carried");
        if (carrier != nullptr) {
            const char* const hint = (m_control == nullptr) ? "" : " Right click a marked hex to unload.";
            ImGui::TextWrapped("In %s.%s", get_tiles().get_unit_type(carrier->type).name.c_str(), hint);
            if (ImGui::Button("Select Carrier")) {
                m_source->pick_unit(carrier->id);
            }
        }
        return;
    }
    const Unit_type& unit_type = get_tiles().get_unit_type(unit.type);
    if (unit_type.cargo_space == 0) {
        return;
    }
    ImGui::SeparatorText("Cargo");
    ImGui::Text("Space %d / %d", unit.cargo_used, unit_type.cargo_space);
    ImGui::Text("Loads in this turn %d / %d", unit.loading_count, unit_type.cargo_load_count_per_turn);
}

void Selection_window::load_imgui(Player_control& control, const Player_view& view, const Unit& unit)
{
    if (unit.cargo_used > 0) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Select a carried unit in the list to unload it");
        ImGui::PopTextWrapPos();
    }
    for (const Load_option& option : m_load_options) {
        const Unit* const cargo = view.find_own_unit(option.unit);
        if (cargo == nullptr) {
            continue;
        }
        std::array<char, 96> label;
        *fmt::format_to_n(label.data(), label.size() - 1, "Load {}", get_tiles().get_unit_type(cargo->type).name).out = '\0';
        ImGui::PushID(static_cast<int>(option.unit));
        ImGui::BeginDisabled(option.result != Command_result::ok);
        const bool is_pressed = ImGui::Button(label.data());
        ImGui::EndDisabled();
        if ((option.result != Command_result::ok) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", c_str(option.result));
        }
        ImGui::PopID();
        if (is_pressed) {
            control.load(unit.id, option.unit);
            return;
        }
    }
}

} // namespace power_deluxe
