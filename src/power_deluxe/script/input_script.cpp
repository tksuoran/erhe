#include "script/input_script.hpp"

#include "game/game.hpp"
#include "frame_demand.hpp"
#include "map_window.hpp"
#include "menu_window.hpp"
#include "player_control.hpp"
#include "program_clock.hpp"
#include "script/view_summary.hpp"
#include "settings_window.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "ui_scale.hpp"

#include "erhe_file/file.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_window/window.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

namespace {

void read_parameters(const nlohmann::json& json, Game_parameters& parameters)
{
    parameters.seed                  = json.value("seed",                  parameters.seed);
    parameters.coastal_city_count    = json.value("coastal_city_count",    parameters.coastal_city_count);
    parameters.land_city_count       = json.value("land_city_count",       parameters.land_city_count);
    parameters.minimum_city_distance = json.value("minimum_city_distance", parameters.minimum_city_distance);
    parameters.starting_city_count   = json.value("starting_city_count",   parameters.starting_city_count);
    parameters.protection_turn_count = json.value("protection_turn_count", parameters.protection_turn_count);
    parameters.starting_technology   = json.value("starting_technology",   parameters.starting_technology);
    parameters.technology_factor     = json.value("technology_factor",     parameters.technology_factor);
    parameters.production_factor     = json.value("production_factor",     parameters.production_factor);
    parameters.max_turn_count        = json.value("max_turn_count",        parameters.max_turn_count);
    parameters.enemy_health          = (json.value("enemy_health", static_cast<int>(parameters.enemy_health)) != 0) ? Enemy_health::shown : Enemy_health::hidden;
    parameters.start_production      = (json.value("start_production", static_cast<int>(parameters.start_production)) != 0) ? Start_production::by_site : Start_production::none;
}

// The place and the size of each shown window in pixels, so that a picture can be cut to some of them
[[nodiscard]] auto list_windows(const ImGuiContext& context) -> nlohmann::json
{
    nlohmann::json windows = nlohmann::json::object();
    for (const ImGuiWindow* const window : context.Windows) {
        const std::string_view name{window->Name};
        const bool             is_popup = (window->Flags & ImGuiWindowFlags_Popup) != 0; // the list of a combo or a menu has no title
        const std::string_view shown = name.substr(0, name.find("##"));
        const std::string_view title = (shown.empty() && is_popup) ? "popup" : shown;
        const bool             is_child = ((window->Flags & ImGuiWindowFlags_ChildWindow) != 0) && !window->DockIsActive;
        if (window->WasActive && !window->Hidden && !is_child && !title.empty()) {
            windows[std::string{title}] = nlohmann::json::array({window->Pos.x, window->Pos.y, window->Size.x, window->Size.y});
        }
    }
    return windows;
}

// Not the stored setting, so that a script does the same everywhere
[[nodiscard]] auto get_access(const nlohmann::json& arguments) -> Host_access
{
    return arguments.value("require_invitation", false) ? Host_access::by_invitation : Host_access::open;
}

}

Input_script::Input_script(const Context& context, const std::string& path)
    : erhe::imgui::Input_script{
        erhe::imgui::Input_script::Context{
            .context_window   = context.context_window,
            .imgui_host       = context.imgui_host,
            .write_screenshot = context.write_screenshot
        },
        path
    }
    , m_context{context}
{
}

auto Input_script::is_ready() -> bool
{
    if (m_context.menu_window.get_game().has_request()) {
        m_status = "the session is not replaced yet";
        return false;
    }
    if (m_context.menu_window.get_game().get_control().is_busy()) {
        m_status = "a command has no result";
        return false;
    }
    return true;
}

auto Input_script::run_step(const nlohmann::json& step) -> Step_state
{
    if (step.contains("host"      )) { return run_host      (step.at("host"      )); }
    if (step.contains("host_parameters")) { return run_host_parameters(step.at("host_parameters")); }
    if (step.contains("join"      )) { return run_join      (step.at("join"      )); }
    if (step.contains("click_hex" )) { return run_click_hex (step.at("click_hex" )); }
    if (step.contains("point_hex" )) { return run_point_hex (step.at("point_hex" )); }
    if (step.contains("finger")) {
        using erhe::window::Finger_phase;
        const nlohmann::json& finger = step.at("finger");
        const std::string phase = finger.at("phase").get<std::string>();
        for (const Finger_phase value : {Finger_phase::down, Finger_phase::move, Finger_phase::up, Finger_phase::cancel}) {
            if (phase == erhe::window::c_str(value)) {
                m_context.context_window.inject_input_event(erhe::window::Input_event{
                    .type = erhe::window::Input_event_type::finger_event,
                    .timestamp_ns = 0,
                    .u = {.finger_event = {
                        .id    = {.device = 0x65726865, .finger = finger.value("id", uint64_t{0})},
                        .phase = value,
                        .x     = finger.at("x").get<float>(),
                        .y     = finger.at("y").get<float>(),
                        .dx    = 0.0f,
                        .dy    = 0.0f
                    }}
                });
                return Step_state::done;
            }
        }
        m_status = "unknown finger phase " + phase;
        return Step_state::failed;
    }
    if (step.contains("turn_screen")) {
        m_context.context_window.turn_emulated_screen();
        return Step_state::done;
    }
    if (step.contains("map_view"  )) { return run_map_view  (step.at("map_view"  )); }
    if (step.contains("map_sprites")) { return run_map_sprites(step.at("map_sprites")); }
    if (step.contains("map_markers")) { return run_map_markers(step.at("map_markers")); }
    if (step.contains("random_seed")) {
        const uint64_t seed = step.at("random_seed").get<uint64_t>();
        m_context.menu_window.get_map_editor().get_map_generator().set_seed(seed);
        m_context.menu_window.get_game().get_host_window().set_random_seed(seed);
        return Step_state::done;
    }
    if (step.contains("tile_set"   )) { return run_tile_set   (step.at("tile_set"   )); }
    if (step.contains("point_map" )) { return run_point_map (step.at("point_map" )); }
    if (step.contains("point_window")) { return run_point_window(step.at("point_window")); }
    if (step.contains("click_map" )) { return run_click_map (step.at("click_map" )); }
    if (step.contains("drag_map"  )) { return run_drag_map  (step.at("drag_map"  )); }
    if (step.contains("presentation_time")) { return run_presentation_time(step.at("presentation_time")); }
    if (step.contains("advance_time")) { return run_advance_time(step.at("advance_time")); }
    if (step.contains("background")) { return run_background(step.at("background")); }
    if (step.contains("view"      )) { return run_view      (step.at("view"      )); }
    if (step.contains("replay_to" )) { return run_replay_to (step.at("replay_to" )); }
    if (step.contains("open_recording")) { return run_open_recording(step.at("open_recording")); }
    if (step.contains("continue"      )) { return run_continue      (step.at("continue"      )); }
    if (step.contains("drag_timeline" )) { return run_drag_timeline (step.at("drag_timeline" )); }
    return erhe::imgui::Input_script::run_step(step);
}

auto Input_script::run_host(const nlohmann::json& arguments) -> Step_state
{
    m_context.menu_window.show_host_window();
    Host_window& host_window = m_context.menu_window.get_game().get_host_window();
    host_window.set_role((arguments.value("role", "player") == "observer") ? Host_role::observer : Host_role::player);
    if (arguments.contains("map_size")) {
        const std::optional<Land_map_size> size = parse_land_map_size(arguments.at("map_size").get<std::string>());
        if (!size.has_value()) {
            m_status = "there is no such map_size";
            return Step_state::failed;
        }
        host_window.set_land_map_size(size.value());
    }
    if (arguments.contains("map_water")) {
        const std::optional<Map_water> water = parse_map_water(arguments.at("map_water").get<std::string>());
        if (!water.has_value()) {
            m_status = "there is no such map_water";
            return Step_state::failed;
        }
        host_window.set_map_water(water.value());
    }
    if (arguments.contains("map")) {
        const std::optional<Map_choice> choice = parse_map_choice(arguments.at("map").get<std::string>());
        if (!choice.has_value()) {
            m_status = "there is no such map";
            return Step_state::failed;
        }
        host_window.set_map_choice(choice.value());
    } else if (arguments.value("role", "player") != "observer") {
        host_window.set_map_choice(Map_choice::map_editor); // the same map in every run
    }
    host_window.set_turn_limit(arguments.value("turn_limit", 60));
    host_window.set_public_address(arguments.value("public_address", ""));
    host_window.set_reach(
        arguments.contains("public_address")       ? Host_reach::forwarded_by_hand :
        arguments.value("open_to_internet", false) ? Host_reach::opened_by_router :
                                                     Host_reach::local_network
    );
    host_window.set_access(get_access(arguments));
    host_window.set_settings(arguments.value("name", "Player 1"), arguments.at("port").get<int>(), arguments.value("player_limit", 2));
    if (arguments.contains("shown_place")) {
        const nlohmann::json& place = arguments.at("shown_place");
        host_window.set_shown_place(place.at("addresses").get<std::vector<std::string>>(), place.at("port").get<int>());
    }
    if (arguments.contains("start_time")) {
        host_window.set_start_time(std::chrono::sys_seconds{std::chrono::seconds{arguments.at("start_time").get<std::int64_t>()}});
    }
    if (arguments.contains("parameters")) {
        static_cast<void>(run_host_parameters(arguments.at("parameters")));
    }
    host_window.open_lobby();
    return Step_state::done;
}

auto Input_script::run_host_parameters(const nlohmann::json& arguments) -> Step_state
{
    Host_window&    host_window = m_context.menu_window.get_game().get_host_window();
    Game_parameters parameters  = host_window.get_parameters();
    read_parameters(arguments, parameters);
    host_window.set_parameters(parameters);
    return Step_state::done;
}

auto Input_script::run_join(const nlohmann::json& arguments) -> Step_state
{
    m_context.menu_window.show_join_window();
    Join_window& join_window = m_context.menu_window.get_game().get_join_window();
    join_window.set_address(arguments.at("address").get<std::string>(), arguments.at("port").get<int>(), arguments.at("name").get<std::string>(), std::nullopt);
    join_window.connect();
    return Step_state::done;
}

auto Input_script::is_condition_met(const std::string& name, const nlohmann::json& value) -> bool
{
    Game&                    game    = m_context.menu_window.get_game();
    const Player_control&    control = game.get_control();
    const Session* const     session = game.get_session();
    const Map_view_source&   source  = game.get_view_source();
    const Replay_control&    replay  = game.get_replay_control();
    const Player_view* const view    = source.get_view();
    if (name == "state") {
        return value.get<std::string>() == ((session != nullptr) ? c_str(session->get_session_state()) : "none");
    }
    if (name == "updates") { // of the program, drawn or not, since the step began
        return ++m_phase > value.get<int>();
    }
    if (name == "lobby_players") {
        return (session != nullptr) && (static_cast<int>(session->get_lobby().player_names.size()) == value.get<int>());
    }
    if (name == "open_seats") {
        return (session != nullptr) && (std::count(session->get_lobby().seat_states.begin(), session->get_lobby().seat_states.end(), Seat_state::open) == value.get<int>());
    }
    if (name == "internet") {
        return value.get<std::string>() == erhe::net::c_str(game.get_internet_status().state);
    }
    if (name == "own_turn") {
        return (view != nullptr) && (control.is_own_turn() == value.get<bool>());
    }
    if (name == "current_player") {
        return (view != nullptr) && (view->current_player == value.get<int>());
    }
    if (name == "min_turn") {
        return (view != nullptr) && (view->turn >= value.get<int>());
    }
    if (name == "min_own_units") {
        return (view != nullptr) && (static_cast<int>(view->own_units.size()) >= value.get<int>());
    }
    if (name == "min_enemy_units") {
        return (view != nullptr) && (static_cast<int>(view->enemy_units.size()) >= value.get<int>());
    }
    if (name == "min_new_reports") {
        return static_cast<int>(control.get_reports().get_new_count()) >= value.get<int>();
    }
    if (name == "min_messages") {
        return control.get_messages().size() >= value.get<std::size_t>();
    }
    if (name == "replay") {
        return replay.is_open() == value.get<bool>();
    }
    if (name == "replay_playing") {
        return replay.is_playing() == value.get<bool>();
    }
    if (name == "replay_at_end") {
        return replay.is_open() && ((replay.get_position() == replay.get_end()) == value.get<bool>());
    }
    if (name == "replay_position") {
        return replay.is_open() && (replay.get_position() == value.get<std::size_t>());
    }
    if (name == "min_replay_position") {
        return replay.is_open() && (replay.get_position() >= value.get<std::size_t>());
    }
    if (name == "min_replay_end") {
        return replay.is_open() && (replay.get_end() >= value.get<std::size_t>());
    }
    if (name == "min_replay_index") {
        return replay.is_open() && (replay.get_index_end() >= value.get<std::size_t>());
    }
    if (name == "reviewing") {
        return game.is_reviewing() == value.get<bool>();
    }
    if (name == "animating"           ) { return value.get<bool>() == game.get_map_presenter().get_animation().is_running(); }
    if (name == "animating") {
        return game.get_map_presenter().get_animation().is_running() == value.get<bool>();
    }
    if (name == "scrubbing") {
        return replay.is_scrubbing() == value.get<bool>();
    }
    if (name == "recap") {
        return (game.get_recap().is_open() && !game.get_recap().is_holding()) == value.get<bool>();
    }
    if (name == "recap_holding") {
        return game.get_recap().is_holding() == value.get<bool>();
    }
    if (name == "recap_playing") {
        return game.get_recap().is_playing() == value.get<bool>();
    }
    if (name == "min_recap_position") {
        return game.get_recap().is_open() && (game.get_recap().get_position() >= value.get<std::size_t>());
    }
    if (name == "min_replays") {
        return game.get_replays_window().get_row_count() >= value.get<std::size_t>();
    }
    if (name == "replays_message") {
        return game.get_replays_window().get_message().find(value.get<std::string>()) != std::string::npos;
    }
    if (name == "min_reports") {
        return source.get_reports().get_reports().size() >= value.get<std::size_t>();
    }
    if (name == "away_players") {
        return (session != nullptr) && (static_cast<int>(session->get_away_players().size()) == value.get<int>());
    }
    if (name == "game_over") {
        return (view != nullptr) && ((view->winner != no_player) == value.get<bool>());
    }
    return erhe::imgui::Input_script::is_condition_met(name, value);
}

// Scrolls the hex into view and moves the pointer onto it; empty until the map has found the hex under the pointer
auto Input_script::point_at_hex(const Tile_coordinate hex) -> std::optional<glm::vec2>
{
    const std::optional<glm::vec2> position = m_context.map_window.get_tile_center(hex);
    if (!position.has_value()) {
        m_status = "the hex is not in view";
        m_context.map_window.scroll_to(hex);
        return std::nullopt;
    }
    if (m_phase == 0) {
        m_input.move(position.value());
        m_phase = 1;
        return std::nullopt;
    }
    if (m_context.map_window.get_hover_tile_position() != hex) {
        m_status = "the map is not under the pointer, or finds another hex there";
        m_phase  = 0;
        return std::nullopt;
    }
    return position;
}

auto Input_script::find_place(const nlohmann::json& arguments) -> std::optional<glm::vec2>
{
    if (!arguments.is_object() || !arguments.contains("hex")) {
        return erhe::imgui::Input_script::find_place(arguments);
    }
    const nlohmann::json&          location = arguments.at("hex");
    const Tile_coordinate          hex{location.at("x").get<coordinate_t>(), location.at("y").get<coordinate_t>()};
    const std::optional<glm::vec2> position = m_context.map_window.get_tile_center(hex);
    if (!position.has_value()) {
        m_status = "the hex is not in view";
        m_context.map_window.scroll_to(hex);
    }
    return position;
}

auto Input_script::run_click_hex(const nlohmann::json& arguments) -> Step_state
{
    const Tile_coordinate          hex{arguments.at("x").get<coordinate_t>(), arguments.at("y").get<coordinate_t>()};
    const std::optional<glm::vec2> position = point_at_hex(hex);
    if (!position.has_value()) {
        return Step_state::running;
    }
    const std::string button_name = arguments.value("button", "left");
    m_input.click(position.value(), (button_name == "right") ? erhe::window::Mouse_button_right : erhe::window::Mouse_button_left);
    return Step_state::done;
}

auto Input_script::run_point_hex(const nlohmann::json& arguments) -> Step_state
{
    const Tile_coordinate hex{arguments.at("x").get<coordinate_t>(), arguments.at("y").get<coordinate_t>()};
    return point_at_hex(hex).has_value() ? Step_state::done : Step_state::running;
}

auto Input_script::run_map_view(const nlohmann::json& arguments) -> Step_state
{
    const std::vector<float> offset = arguments.value("offset", std::vector<float>{0.0f, 0.0f});
    if (offset.size() != 2) {
        m_status = "the offset has two numbers";
        return Step_state::failed;
    }
    m_context.map_window.set_view(
        Tile_coordinate{arguments.at("x").get<coordinate_t>(), arguments.at("y").get<coordinate_t>()},
        arguments.at("zoom").get<float>(),
        glm::vec2{offset[0], offset[1]}
    );
    return Step_state::done;
}

auto Input_script::run_map_sprites(const nlohmann::json& arguments) -> Step_state
{
    std::vector<Map_sprite> sprites;
    for (const nlohmann::json& sprite : arguments) {
        const unit_tile_t      unit_tile = sprite.value("unit_tile", unit_tile_t{0}); // in place of a shape; an icon when the units are icons
        const Pixel_coordinate shape     = (unit_tile != 0)
            ? m_context.tile_renderer.get_unit_shape(unit_tile)
            : Pixel_coordinate{sprite.at("shape").at(0).get<pixel_t>(), sprite.at("shape").at(1).get<pixel_t>()};
        sprites.push_back(
            Map_sprite{
                .position     = Tile_coordinate{sprite.at("x").get<coordinate_t>(), sprite.at("y").get<coordinate_t>()},
                .texel_offset = glm::vec2{sprite.at("offset").at(0).get<float>(), sprite.at("offset").at(1).get<float>()},
                .shape        = shape,
                .opacity      = sprite.value("opacity", 1.0f),
                .scale        = sprite.value("scale", 1.0f),
                .unit_tile    = unit_tile
            }
        );
    }
    m_context.map_window.set_sprites(sprites);
    return Step_state::done;
}

// Done when the set is loaded, at the start of a frame
auto Input_script::run_tile_set(const nlohmann::json& arguments) -> Step_state
{
    if (m_phase == 0) {
        m_context.menu_window.get_settings_window().set_tile_set(arguments.get<std::string>());
        m_phase = 1;
    }
    return m_context.tile_renderer.has_requested_terrain_set() ? Step_state::running : Step_state::done;
}

auto Input_script::run_map_markers(const nlohmann::json& arguments) -> Step_state
{
    std::vector<Map_marker> markers;
    for (const nlohmann::json& marker : arguments) {
        const std::string shape = marker.value("shape", std::string{"corners"});
        const direction_t side  = marker.value("side", direction_north);
        if (((shape != "corners") && (shape != "dot") && (shape != "edge")) || (side < direction_first) || (side > direction_last)) {
            m_status = fmt::format("map_markers: shape '{}' or side {} is not known", shape, side);
            return Step_state::failed;
        }
        markers.push_back(
            Map_marker{
                .position = Tile_coordinate{marker.at("x").get<coordinate_t>(), marker.at("y").get<coordinate_t>()},
                .shape    = (shape == "dot") ? Map_marker_shape::dot : (shape == "edge") ? Map_marker_shape::edge : Map_marker_shape::corners,
                .color    = marker.value("color", 0xffffffffu),
                .side     = side
            }
        );
    }
    m_context.map_window.set_markers(markers);
    return Step_state::done;
}

auto Input_script::point_at_map(const nlohmann::json& arguments) -> std::optional<glm::vec2>
{
    const glm::vec2 position_in_map{arguments.at("x").get<float>(), arguments.at("y").get<float>()};
    const glm::vec2 position = m_context.map_window.get_content_position() + position_in_map;
    if (m_phase == 0) {
        m_input.move(position);
        m_phase = 1;
        return std::nullopt;
    }
    if (m_context.map_window.get_hover_window_position() != position_in_map) {
        m_status = "the map is not under the pointer";
        m_phase  = 0;
        return std::nullopt;
    }
    return position;
}

auto Input_script::run_point_map(const nlohmann::json& arguments) -> Step_state
{
    return point_at_map(arguments).has_value() ? Step_state::done : Step_state::running;
}

auto Input_script::run_point_window(const nlohmann::json& arguments) -> Step_state
{
    m_input.move(glm::vec2{arguments.at("x").get<float>(), arguments.at("y").get<float>()});
    return Step_state::done;
}

auto Input_script::run_click_map(const nlohmann::json& arguments) -> Step_state
{
    const std::optional<glm::vec2> position = point_at_map(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    m_input.click(position.value(), erhe::window::Mouse_button_left);
    return Step_state::done;
}

auto Input_script::run_drag_map(const nlohmann::json& arguments) -> Step_state
{
    const std::optional<glm::vec2> from = point_at_map(arguments.at("from"));
    if (!from.has_value()) {
        return Step_state::running;
    }
    const nlohmann::json& to = arguments.at("to");
    m_input.drag(
        from.value(),
        m_context.map_window.get_content_position() + glm::vec2{to.at("x").get<float>(), to.at("y").get<float>()},
        erhe::window::Mouse_button_right
    );
    return Step_state::done;
}

auto Input_script::run_replay_to(const nlohmann::json& arguments) -> Step_state
{
    Replay_control&   replay   = m_context.menu_window.get_game().get_replay_control();
    const std::size_t position = arguments.get<std::size_t>();
    if (!replay.is_open() || (replay.get_end() < position)) {
        m_status = "the game has no such position yet";
        return Step_state::running;
    }
    replay.pause();
    replay.go_to(position);
    return Step_state::done;
}

auto Input_script::run_open_recording(const nlohmann::json& arguments) -> Step_state
{
    m_context.menu_window.get_game().request_open_recording(arguments.get<std::string>());
    return Step_state::done;
}

auto Input_script::run_continue(const nlohmann::json& arguments) -> Step_state
{
    const auto get_optional = [&arguments](const char* const name) -> std::optional<int> {
        return arguments.contains(name) ? std::optional<int>{arguments.at(name).get<int>()} : std::nullopt;
    };
    m_context.menu_window.continue_recording(arguments.at("path").get<std::string>(), get_optional("port"), get_optional("turn_limit"), get_access(arguments), Start_policy::by_hand);
    return Step_state::done;
}

// Presses on the timeline at the first position, and releases it at the second
auto Input_script::run_drag_timeline(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the timeline is not shown";
    const nlohmann::json            item{{"item", "Timeline"}, {"window", "Replay"}};
    const std::optional<glm::vec2>  center = find_item(item);
    if (!center.has_value()) {
        return Step_state::running;
    }
    const erhe::imgui::Item_record* const record = find_record_now(item);
    const Replay_control&                 replay = m_context.menu_window.get_game().get_replay_control();
    if ((record == nullptr) || !replay.is_open() || (replay.get_end() == 0)) {
        return Step_state::running;
    }
    const auto get_x = [record, &replay](const std::size_t position) -> float {
        return record->x0 + ((record->x1 - record->x0) * (static_cast<float>(position) / static_cast<float>(replay.get_end())));
    };
    m_input.drag(
        glm::vec2{get_x(arguments.at("from").get<std::size_t>()), center.value().y},
        glm::vec2{get_x(arguments.at("to").get<std::size_t>()),   center.value().y},
        erhe::window::Mouse_button_left
    );
    return Step_state::done;
}

auto Input_script::run_presentation_time(const nlohmann::json& arguments) -> Step_state
{
    Game& game = m_context.menu_window.get_game();
    if (arguments.is_number()) {
        game.step_presentation_time(arguments.get<double>());
        return Step_state::done;
    }
    if (arguments == "run") {
        game.run_presentation_time();
        return Step_state::done;
    }
    m_status = "a number of seconds or \"run\"";
    return Step_state::failed;
}

auto Input_script::run_advance_time(const nlohmann::json& arguments) -> Step_state
{
    constexpr double max_seconds = 86400.0;
    const double     seconds     = arguments.get<double>();
    if (!(seconds > 0.0) || (seconds > max_seconds)) {
        m_status = fmt::format("a number of seconds, more than 0 and at most {}", max_seconds);
        return Step_state::failed;
    }
    if (m_context.clock.get_mode() != Clock_mode::deterministic) {
        m_status = "it needs ERHE_DETERMINISTIC_CLOCK=1";
        return Step_state::failed;
    }
    m_context.clock.advance(std::chrono::duration_cast<Program_clock::Duration>(std::chrono::duration<double>{seconds}));
    return Step_state::done;
}

// As Android tells that another application is in front, and that this one is again
auto Input_script::run_background(const nlohmann::json& arguments) -> Step_state
{
    using erhe::window::Application_place;
    m_context.context_window.inject_application_place(arguments.get<bool>() ? Application_place::background : Application_place::foreground);
    return Step_state::done;
}

// Written under another name first, so that nobody reads half of it
auto Input_script::run_view(const nlohmann::json& arguments) -> Step_state
{
    if (m_item_phase == Item_phase::record) {
        m_context.imgui_host.request_item_recording();
        m_item_phase = Item_phase::look;
        return Step_state::running;
    }
    const std::filesystem::path path{arguments.get<std::string>()};
    nlohmann::json       summary       = make_view_summary(m_context.menu_window.get_game());
    summary["items"]          = list_items(Item_filter::all);
    summary["disabled_items"] = list_items(Item_filter::disabled);
    summary["item_rects"]     = list_item_rects(get_pixels_per_dp());
    summary["windows"]    = list_windows(*m_context.imgui_host.get_imgui_context());
    summary["text_input"] = m_context.imgui_host.get_imgui_context()->PlatformImeData.WantVisible; // the on-screen keyboard
    summary["keys"]       = make_key_summary(m_context.commands);
    summary["manual"]     = make_manual_summary(m_context.menu_window.get_manual());
    summary["touch"]      = make_touch_summary(m_context.touch_ui, m_context.menu_window.get_game(), *m_context.imgui_host.get_imgui_context());
    summary["map_window"] = make_map_window_summary(m_context.map_window, m_context.tile_renderer);
    summary["frames"]     = nlohmann::json{{"updates", m_context.frame_counts.updates}, {"drawn", m_context.frame_counts.drawn}};
    summary["tile_set"]   = m_context.tile_renderer.terrain_set_name();
    summary["tile_set_reload_count"] = m_context.tile_renderer.get_terrain_reload_count();
    summary["tile_sets"]  = nlohmann::json::array();
    for (const Terrain_set_entry& set : m_context.tile_renderer.get_terrain_sets()) {
        summary["tile_sets"].push_back(set.directory);
    }
    if (!summary["map_window"].is_null()) {
        const std::optional<Tile_coordinate> hover_tile = m_context.map_window.get_hover_tile_position();
        const std::optional<int>             distance   = hover_tile.has_value() ? m_context.menu_window.get_game().get_map_presenter().get_distance(hover_tile.value()) : std::nullopt;
        summary["map_window"]["hover_distance"] = distance.has_value() ? nlohmann::json(distance.value()) : nlohmann::json{};
    }
    const Oracle_window& oracle_window = m_context.menu_window.get_oracle_window();
    summary["oracle"] = oracle_window.is_window_visible() ? make_oracle_summary(oracle_window.get_tiles(), oracle_window.get_explorer()) : nlohmann::json{};
    m_status.clear();
    const std::string text = summary.dump(1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
    return erhe::file::write_file_via_temp(path, text, &m_status) ? Step_state::done : Step_state::failed;
}

} // namespace power_deluxe
