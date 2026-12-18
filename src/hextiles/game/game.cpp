#include "game/game.hpp"

#include "map_window.hpp"
#include "menu_window.hpp"
#include "tiles.hpp"
#include "tile_renderer.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <array>
#include <cmath>

namespace hextiles {

auto Move_unit_command::try_call() -> bool
{
    m_game.move_unit(m_direction);
    return true;
}

auto Select_unit_command::try_call() -> bool
{
    m_game.select_unit(m_direction);
    return true;
}

Game::Game(
    erhe::commands::Commands&    commands,
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Map_window&                  map_window,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer,
    Tiles&                       tiles
)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Game", "game"}
    , m_map_window{map_window}
    , m_menu_window{menu_window}
    , m_tile_renderer{tile_renderer}
    , m_tiles{tiles}
    , m_move_unit_n_command         {commands, *this, "Game.move_unit_n",    direction_north     }
    , m_move_unit_ne_command        {commands, *this, "Game.move_unit_ne",   direction_north_east}
    , m_move_unit_se_command        {commands, *this, "Game.move_unit_se",   direction_south_east}
    , m_move_unit_s_command         {commands, *this, "Game.move_unit_s",    direction_south     }
    , m_move_unit_sw_command        {commands, *this, "Game.move_unit_sw",   direction_south_west}
    , m_move_unit_nw_command        {commands, *this, "Game.move_unit_nw",   direction_north_west}
    , m_select_previous_unit_command{commands, *this, "Game.select_previous_unit", -1}
    , m_select_next_unit_command    {commands, *this, "Game.select_next_unit",      1}
{
    commands.register_command(&m_move_unit_n_command );
    commands.register_command(&m_move_unit_ne_command);
    commands.register_command(&m_move_unit_se_command);
    commands.register_command(&m_move_unit_s_command );
    commands.register_command(&m_move_unit_sw_command);
    commands.register_command(&m_move_unit_nw_command);
    commands.register_command(&m_select_previous_unit_command);
    commands.register_command(&m_select_next_unit_command);
    commands.bind_command_to_key(&m_move_unit_n_command,          erhe::window::Key_home,      erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_move_unit_ne_command,         erhe::window::Key_page_up,   erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_move_unit_se_command,         erhe::window::Key_page_down, erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_move_unit_s_command,          erhe::window::Key_end,       erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_move_unit_sw_command,         erhe::window::Key_delete,    erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_move_unit_nw_command,         erhe::window::Key_insert,    erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_select_previous_unit_command, erhe::window::Key_left,      erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key(&m_select_next_unit_command,     erhe::window::Key_right,     erhe::commands::Button_trigger::Button_released);

    hide_window();
}

auto Game::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

void Game::imgui()
{
    constexpr ImVec2 button_size{110.0f, 0.0f};

    if (m_state.players.empty()) {
        return;
    }

    const Player& player = m_state.players[m_state.current_player];
    ImGui::Text("Player: %s", player.name.c_str());
    ImGui::Text("Turn %d, Round %d / %d", m_state.turn, m_state.round, get_round_count(m_state.parameters, m_state.turn));
    ImGui::Text("Technology: %d", player.technology);
    if (m_state.winner != no_player) {
        ImGui::Text("%s has won the game", m_state.players[m_state.winner].name.c_str());
    } else if (ImGui::Button("End Round", button_size)) {
        end_round();
    }

    if (ImGui::Button("Back to Menu", button_size)) {
        hide_window();
        m_map_window.set_map(nullptr);
        m_map_window.hide_window();
        m_menu_window.show_window();
        return;
    }

    player_imgui();
    update_selection_blink();

    // Advance production for all cities
    // Select city production next/prev unit type
    // Set unit on hold
    //      attack unit
    //      capture city
    //      rename city
    // Build - Fortify
    // Build - Road
    // Build - Bridge
    // Build - Plain
    // Build - Field
    // Kill unit (suicide)
    // Set/unset unit ready for loading
    // Ranged attack
    // Cycle grid modes
    // Toggle battletype (surface/submerged)

    // unit statistics window
    // unit production window
}

void Game::player_imgui()
{
    constexpr ImVec2 button_size{110.0f, 0.0f};

    if (ImGui::Button("Next Unit", button_size)) {
        select_unit(1);
    }

    if (ImGui::Button("Previous Unit", button_size)) {
        select_unit(-1);
    }

    const Unit* unit = get_selected_unit();
    if (unit != nullptr) {
        if (is_city(m_tiles, *unit)) {
            city_imgui(*unit);
        } else {
            unit_imgui(*unit);
        }
    }
    if (m_last_result != Command_result::ok) {
        ImGui::TextUnformatted(c_str(m_last_result));
    }
    events_imgui();
}

void Game::city_imgui(const Unit& city)
{
    const unit_tile_t unit_tile = m_tile_renderer.get_single_unit_tile(city.player, city.type);
    const Unit_type&  product   = m_tiles.get_unit_type(city.production);

    ImGui::Text("City %u", city.id);
    ImGui::SameLine();
    m_tile_renderer.unit_image(unit_tile, 2);
    ImGui::SameLine();
    ImGui::Text("%s", city.name.c_str());
    ImGui::Text("%d, %d", city.location.x, city.location.y);
    ImGui::Text("Product: %s", product.name.c_str());
    ImGui::Text("PT: %d/%d", city.production_progress, product.production_time);

    // Rule R6 of doc/plans/hextiles_mvp.md decides the choices; the rules refuse the rest
    const Player& player     = m_state.players[city.player];
    const int     technology = (player.technology * m_state.parameters.technology_factor) / 10;
    if (ImGui::BeginCombo("Production", product.name.c_str())) {
        for (unit_t type = 0; type < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type) {
            const Unit_type& unit_type = m_tiles.get_unit_type(type);
            const bool       allowed   = (type == Unit_none) || ((unit_type.production_time > 0) && (unit_type.city_size == 0) && (unit_type.tech_level <= technology));
            if (!allowed) {
                continue;
            }
            const char* label = (type == Unit_none) ? "None" : unit_type.name.c_str();
            if (ImGui::Selectable(label, type == city.production)) {
                set_production(city, type);
            }
        }
        ImGui::EndCombo();
    }
}

void Game::set_production(const Unit& city, const unit_t type)
{
    execute_command(Set_production_command{.city = city.id, .type = type});
}

void Game::unit_imgui(const Unit& unit)
{
    const unit_tile_t unit_tile = m_tile_renderer.get_single_unit_tile(unit.player, unit.type);
    const Unit_type&  unit_type = m_tiles.get_unit_type(unit.type);

    ImGui::Text("Unit %u", unit.id);
    ImGui::SameLine();
    m_tile_renderer.unit_image(unit_tile, 2);
    ImGui::SameLine();
    ImGui::Text("%s", unit_type.name.c_str());
    ImGui::Text("%d, %d", unit.location.x, unit.location.y);
    ImGui::Text("Hit Points: %d / %d", unit.hit_points, unit_type.hit_points);
    ImGui::Text("Move Points: %d / %d", unit.move_points, unit_type.move_points[0]);
    ImGui::Text("Fuel: %d / %d", unit.fuel, unit_type.fuel);
    if (ImGui::Button("Capture", ImVec2{110.0f, 0.0f})) {
        execute_command(Capture_command{.unit = unit.id});
        return;
    }
    cargo_imgui(unit);
}

void Game::cargo_imgui(const Unit& unit)
{
    if (unit.carrier != no_unit_id) {
        ImGui::TextUnformatted("Carried: move it to unload");
        return;
    }
    const Unit_type& unit_type = m_tiles.get_unit_type(unit.type);
    if (unit_type.cargo_space == 0) {
        return;
    }
    ImGui::Text("Cargo: %d / %d", unit.cargo_used, unit_type.cargo_space);
    for (const Unit& other : m_state.units) {
        const Unit_type& other_type = m_tiles.get_unit_type(other.type);
        if (other.carrier == unit.id) {
            ImGui::BulletText("%s %u", other_type.name.c_str(), other.id);
            continue;
        }
        const bool can_offer =
            (other.player == unit.player) &&
            (other.carrier == no_unit_id) &&
            ((other_type.move_type_bits & unit_type.cargo_types) != 0u) &&
            (m_state.map.distance(unit.location, other.location) <= 1);
        if (can_offer && ImGui::Button(fmt::format("Load {} {}", other_type.name, other.id).c_str())) {
            execute_command(Load_command{.carrier = unit.id, .unit = other.id});
            return; // the units can have changed
        }
    }
}

void Game::events_imgui()
{
    const Player_view& view = get_view();
    if (view.event_lines.empty()) {
        return;
    }
    ImGui::SeparatorText("Events");
    for (const std::string& line : view.event_lines) {
        ImGui::TextUnformatted(line.c_str());
    }
}

auto Game::describe(const Game_event& event) const -> std::string
{
    const std::string& player = m_state.players[event.player].name;
    const std::string  unit   = fmt::format("{} {} ({}, {})", player, m_tiles.get_unit_type(event.unit_type).name, event.location.x, event.location.y);
    switch (event.type) {
        case Event_type::attack:              return fmt::format("{} attacks {} ({}, {})", unit, m_state.players[event.other_player].name, event.other_location.x, event.other_location.y);
        case Event_type::unit_damaged:        return fmt::format("{} lost {} hit points {}", unit, event.amount, c_str(event.cause));
        case Event_type::unit_destroyed:      return fmt::format("{} was destroyed {}", unit, c_str(event.cause));
        case Event_type::city_captured:       return fmt::format("{} was captured", unit);
        case Event_type::production_finished: return fmt::format("{} was produced", unit);
        case Event_type::player_eliminated:   return fmt::format("{} is out of the game", player);
        case Event_type::game_won:            return fmt::format("{} has won the game", player);
        default:                              return {};
    }
}

void Game::add_event_lines()
{
    constexpr std::size_t max_line_count = 12;

    for (const Game_event& event : m_events) {
        const std::string line = describe(event);
        for (std::size_t player = 0; player < m_views.size(); ++player) {
            if (!is_known_to(event, static_cast<int>(player))) {
                continue;
            }
            std::vector<std::string>& lines = m_views[player].event_lines;
            if (lines.size() == max_line_count) {
                lines.erase(lines.begin());
            }
            lines.push_back(line);
        }
    }
}

auto Game::new_game(
    const Map&                         map,
    const Game_parameters&             parameters,
    const std::span<const std::string> player_names
) -> Setup_result
{
    const Setup_result result = create_game(m_tiles, map, parameters, player_names, m_state);
    if (result != Setup_result::ok) {
        return result;
    }

    const unit_tile_t fog_of_war = m_tile_renderer.get_special_unit_tile(Special_unit_tiles::fog_of_war);
    m_views.assign(m_state.players.size(), Player_view{});
    for (Player_view& view : m_views) {
        view.unit_tiles.reset(map.width(), map.height(), fog_of_war);
    }
    m_last_result = Command_result::ok;
    show_current_player_view();
    return result;
}

void Game::end_round()
{
    execute_command(End_round_command{});
}

void Game::execute_command(const Game_command& command)
{
    const int previous_player = m_state.current_player;
    m_last_result = execute(m_tiles, m_state, m_state.current_player, command, m_events);
    if (m_last_result != Command_result::ok) {
        return;
    }
    add_event_lines();
    if (m_state.current_player != previous_player) { // also when a player lost its last unit
        show_current_player_view();
    } else {
        update_view();
    }
}

void Game::show_current_player_view()
{
    Player_view& view = get_view();
    if (get_selected_unit() == nullptr) {
        select_player_unit(1);
    }
    update_view();
    m_map_window.set_map(&m_state.known_terrain.at(m_state.current_player).terrain, &view.unit_tiles);
    const Unit* unit = get_selected_unit();
    if (unit != nullptr) {
        m_map_window.scroll_to(unit->location);
    }
}

void Game::update_view()
{
    Player_view& view = get_view();

    compute_vision(m_tiles, m_state, m_state.current_player, m_vision);
    const Known_terrain& known_terrain = m_state.known_terrain.at(m_state.current_player);
    const unit_tile_t    fog_of_war    = m_tile_renderer.get_special_unit_tile(Special_unit_tiles::fog_of_war);
    const unit_tile_t    half_fog      = m_tile_renderer.get_special_unit_tile(Special_unit_tiles::half_fog_of_war);
    m_state.map.for_each_tile(
        [this, &view, &known_terrain, fog_of_war, half_fog](const Tile_coordinate position) -> void {
            unit_tile_t unit_tile = fog_of_war;
            if (m_vision.is_visible(position)) {
                unit_tile = get_unit_tile(position);
            } else if (known_terrain.is_known(position)) {
                unit_tile = half_fog;
            }
            view.unit_tiles.set_unit_tile(position, unit_tile);
        }
    );
    draw_selected_unit();
}

void Game::update_selection_blink()
{
    const bool show_selected_unit = std::sin(ImGui::GetTime() * 10.0) > 0.0;
    if (show_selected_unit != m_show_selected_unit) {
        m_show_selected_unit = show_selected_unit;
        draw_selected_unit();
    }
}

void Game::draw_selected_unit()
{
    const Unit* unit = get_selected_unit();
    if (unit == nullptr) {
        return;
    }
    const unit_tile_t unit_tile = m_show_selected_unit
        ? m_tile_renderer.get_single_unit_tile(unit->player, unit->type)
        : get_unit_tile(unit->location, unit->id);
    get_view().unit_tiles.set_unit_tile(unit->location, unit_tile);
}

auto Game::move_unit(const direction_t direction) -> bool
{
    if (m_state.players.empty() || !is_window_visible()) {
        return false;
    }
    const Unit* unit = get_selected_unit();
    if (unit == nullptr) {
        return false;
    }
    const Tile_coordinate target = m_state.map.neighbor(unit->location, direction);
    if (unit->carrier != no_unit_id) {
        execute_command(Unload_command{.unit = unit->id, .target = target});
    } else {
        execute_command(Move_command{.unit = unit->id, .target = target});
    }
    return true;
}

auto Game::select_unit(const int direction) -> bool
{
    if (m_state.players.empty() || !is_window_visible()) {
        return false;
    }
    select_player_unit(direction);
    update_view();
    return true;
}

void Game::select_player_unit(const int direction)
{
    // Own units are in the order of their ids; the search wraps around
    const unit_id_t selected_unit = get_view().selected_unit;
    const Unit*     first         = nullptr;
    const Unit*     previous      = nullptr;
    const Unit*     next          = nullptr;
    const Unit*     last          = nullptr;
    for (const Unit& unit : m_state.units) {
        if (unit.player != m_state.current_player) {
            continue;
        }
        if (first == nullptr) {
            first = &unit;
        }
        if (unit.id < selected_unit) {
            previous = &unit;
        }
        if ((unit.id > selected_unit) && (next == nullptr)) {
            next = &unit;
        }
        last = &unit;
    }
    if (first == nullptr) {
        return;
    }
    if (direction > 0) {
        get_view().selected_unit = ((next != nullptr) ? next : first)->id;
    } else {
        get_view().selected_unit = ((previous != nullptr) ? previous : last)->id;
    }
    m_last_result = Command_result::ok;
}

auto Game::get_unit_tile(const Tile_coordinate position, const unit_id_t ignore) const -> unit_tile_t
{
    const Unit*                             first_unit{nullptr};
    int                                     unit_count{0};
    std::array<int, Battle_type::bit_count> battle_type_players{}; // 0 is no player

    for (const Unit& unit : m_state.units) {
        if ((unit.location != position) || (unit.id == ignore) || (unit.carrier != no_unit_id)) {
            continue;
        }
        if ((unit.player != m_state.current_player) && !m_vision.is_enemy_visible(unit.id)) {
            continue;
        }
        if (is_city(m_tiles, unit)) {
            return m_tile_renderer.get_single_unit_tile(unit.player, unit.type);
        }
        battle_type_players[m_tiles.get_unit_type(unit.type).battle_type] = unit.player + 1;
        if (first_unit == nullptr) {
            first_unit = &unit;
        }
        ++unit_count;
    }

    if (unit_count == 0) {
        return m_tile_renderer.get_special_unit_tile(7);
    }
    if (unit_count == 1) {
        return m_tile_renderer.get_single_unit_tile(first_unit->player, first_unit->type);
    }
    return m_tile_renderer.get_multi_unit_tile(battle_type_players);
}

auto Game::get_view() -> Player_view&
{
    return m_views.at(m_state.current_player);
}

auto Game::get_selected_unit() -> const Unit*
{
    return m_state.find_unit(get_view().selected_unit);
}

} // namespace hextiles
