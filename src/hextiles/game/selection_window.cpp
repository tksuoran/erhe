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
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace hextiles {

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
    m_fire_result = m_control->check_order(Order_mode::fire);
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

void Selection_window::unit_info_imgui()
{
    const Player_view* const             view     = m_source->get_view();
    const std::optional<Tile_coordinate> position = m_source->get_selected_hex();
    if ((view == nullptr) || !position.has_value()) {
        big_text("Nothing selected", ImGui::GetStyle().Colors[ImGuiCol_Text]);
        ImGui::TextDisabled("Tap a unit or a city, or Next for the first unit that can still move.");
        return;
    }
    hex_imgui(*view, position.value());
    stack_imgui(*view, position.value());
    const Unit* const unit = m_source->get_selected_unit();
    if ((unit == nullptr) || is_city(get_tiles(), *unit)) {
        return;
    }
    if (m_control != nullptr) {
        move_to_imgui(*m_control, *unit);
    }
    cargo_space_imgui(*view, *unit);
    fuel_imgui(*unit);
    condition_imgui(*unit);
    besieged_imgui();
    strength_imgui(*unit);
}

void Selection_window::load_orders_imgui()
{
    const Player_view* const view = m_source->get_view();
    const Unit* const        unit = m_source->get_selected_unit();
    ImGui::SeparatorText("Load");
    if ((view == nullptr) || (unit == nullptr) || (m_control == nullptr) || m_load_options.empty()) {
        ImGui::TextDisabled("Nothing to load beside the unit");
        return;
    }
    load_imgui(*m_control, *view, *unit);
}

void Selection_window::more_orders_imgui()
{
    const Unit* const unit = m_source->get_selected_unit();
    ImGui::SeparatorText("Orders");
    if ((unit == nullptr) || (m_control == nullptr) || is_city(get_tiles(), *unit)) {
        ImGui::TextDisabled("No unit is selected");
        return;
    }
    mode_imgui(*m_control, *unit);
    fire_imgui(*m_control, *unit);
    building_imgui(*m_control, *unit);
    ImGui::BeginDisabled(!m_control->is_own_turn());
    disband_imgui(*unit);
    ImGui::EndDisabled();
    capture_imgui(*m_control, *unit);
}

void Selection_window::questions_imgui()
{
    const Player_view* const view = m_source->get_view();
    if ((view != nullptr) && (m_control != nullptr)) {
        disband_popup_imgui(*m_control, *view);
    }
}

auto Selection_window::has_load_options() const -> bool
{
    return !m_load_options.empty();
}

auto Selection_window::get_selected_city() const -> const Unit*
{
    const Unit* const unit = m_source->get_selected_unit();
    return ((unit != nullptr) && (m_source->get_view() != nullptr) && is_city(get_tiles(), *unit)) ? unit : nullptr;
}

void Selection_window::city_info_imgui()
{
    const Unit* const city = get_selected_city();
    if (city == nullptr) {
        big_text("No city selected", ImGui::GetStyle().Colors[ImGuiCol_Text]);
        ImGui::TextDisabled("Tap a city on the map.");
        return;
    }
    const Player_view& view = *m_source->get_view();
    if (m_control != nullptr) {
        city_name_imgui(*m_control, *city);
    } else {
        ImGui::TextUnformatted(city->name.c_str());
    }
    if (city->production != Unit_none) {
        m_tile_renderer.unit_image(m_tile_renderer.get_single_unit_tile(city->player, city->production), image_scale);
        ImGui::SameLine();
        ImGui::Text("Makes %s", get_tiles().get_unit_type(city->production).name.c_str());
    }
    progress_imgui(view, *city);
    ImGui::Text("Size %d", get_tiles().get_unit_type(city->type).city_size);
    city_fields_imgui(view, *city);
    city_condition_imgui(*city);
    besieged_imgui();
}

void Selection_window::products_imgui()
{
    const Unit* const city = get_selected_city();
    if ((city == nullptr) || (m_control == nullptr)) {
        return;
    }
    ImGui::BeginDisabled(!m_control->is_own_turn());
    product_list(*m_control, *m_source->get_view(), get_tiles(), m_tile_renderer, *city);
    ImGui::EndDisabled();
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
    const Map& map         = view.known_terrain.terrain;
    const int  field_count = count_city_fields(get_tiles(), map, city.location);
    if (city.production == Unit_none) {
        ImGui::Text("Fields %d of %d", field_count, max_city_field_count);
    } else {
        const int factor         = view.parameters.production_factor;
        const int time           = get_production_time(get_tiles(), map, city, city.production, factor);
        const int without_fields = get_production_time(get_tiles(), city.type, city.production, factor, 0);
        ImGui::Text("Fields %d of %d: %d turn%s instead of %d", field_count, max_city_field_count, time, (time == 1) ? "" : "s", without_fields);
    }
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
    progress_imgui(view, city);
}

void Selection_window::progress_imgui(const Player_view& view, const Unit& city)
{
    if (city.production == Unit_none) {
        ImGui::TextColored(warning_color, "The city produces nothing");
        return;
    }
    const int factor    = view.parameters.production_factor;
    const int time      = get_production_time(get_tiles(), view.known_terrain.terrain, city, city.production, factor);
    const int remaining = std::max(1, time - city.production_progress);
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
    strength_imgui(unit);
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

void Selection_window::strength_imgui(const Unit& unit)
{
    constexpr std::array<const char*, 4> targets{"Air", "Ground", "Sea", "Sub"}; // in the order of Battle_type

    const Unit_type& unit_type = get_tiles().get_unit_type(unit.type);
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

// Also for a carrier that fires, which has Load in the row of commands
void Selection_window::fire_imgui(Player_control& control, const Unit& unit)
{
    if (!has_ranged_attack(get_tiles().get_unit_type(unit.type), unit.mode)) {
        return;
    }
    ImGui::BeginDisabled(m_fire_result != Command_result::ok);
    if (sized_button("Fire At", button_width)) {
        control.arm_order(Order_mode::fire);
    }
    ImGui::EndDisabled();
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
        if (is_pressed && is_touch() && (building == Building::demolition)) {
            control.arm_order(Order_mode::demolish);
        } else if (is_pressed && (building == Building::demolition)) {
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
            const char* const hint = (m_control == nullptr) ? "" : (is_touch() ? " An arrow unloads it." : " Right click a marked hex to unload.");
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

} // namespace hextiles
