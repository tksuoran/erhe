#include "script/input_script.hpp"

#include "game/game.hpp"
#include "hextiles_log.hpp"
#include "map_window.hpp"
#include "menu_window.hpp"
#include "player_control.hpp"
#include "script/view_summary.hpp"
#include "settings_window.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"

#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_window/window.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace hextiles {

namespace {

constexpr double default_timeout_s        = 30.0;
constexpr int    screenshot_settle_frames = 3;

// The part of an ImGui label that is shown
[[nodiscard]] auto get_shown_label(const std::string_view label) -> std::string_view
{
    const std::size_t end = label.find("##");
    return (end == std::string_view::npos) ? label : label.substr(0, end);
}

[[nodiscard]] auto find_window(const ImGuiContext& context, const ImGuiID id) -> const ImGuiWindow*
{
    for (const ImGuiWindow* const window : context.Windows) {
        if (window->ID == id) {
            return window;
        }
    }
    return nullptr;
}

[[nodiscard]] auto is_in_window(const ImGuiWindow* window, const std::string_view name) -> bool
{
    for (; window != nullptr; window = window->ParentWindow) {
        if (get_shown_label(window->Name) == name) {
            return true;
        }
    }
    return false;
}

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
}

// Not the stored setting, so that a script does the same everywhere
[[nodiscard]] auto get_access(const nlohmann::json& arguments) -> Host_access
{
    return arguments.value("require_invitation", false) ? Host_access::by_invitation : Host_access::open;
}

}

Input_script::Input_script(const Context& context, const std::string& path)
    : m_context{context}
    , m_input  {context.context_window, *context.imgui_host.get_imgui_context()}
{
    if (!load_steps(path)) {
        m_has_failed = true;
        return;
    }
    begin_step();
}

auto Input_script::is_finished() const -> bool
{
    return m_has_failed || (m_steps.empty() && !m_input.is_busy());
}

auto Input_script::has_failed() const -> bool
{
    return m_has_failed;
}

auto Input_script::load_steps(const std::string& path) -> bool
{
    std::ifstream        file{path};
    const nlohmann::json steps = nlohmann::json::parse(file, nullptr, false);
    if (!steps.is_array()) {
        log_script->error("{} is not a JSON list of steps", path);
        return false;
    }
    m_steps.insert(m_steps.begin(), steps.begin(), steps.end());
    return true;
}

void Input_script::begin_step()
{
    m_phase      = 0;
    m_item_phase = Item_phase::record;
    m_item_position.reset();
    m_status.clear();
    if (m_steps.empty()) {
        return;
    }
    ++m_step_number;
    const nlohmann::json& step      = m_steps.front();
    const double          timeout_s = step.is_object() ? step.value("timeout_s", default_timeout_s) : default_timeout_s;
    m_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{static_cast<int64_t>(timeout_s * 1000.0)};
    log_script->info("Step {}: {}", m_step_number, step.dump());
}

void Input_script::fail(const std::string& reason)
{
    log_script->error("Step {} failed: {}: {}", m_step_number, m_steps.front().dump(), reason);
    m_has_failed = true;
}

void Input_script::update()
{
    if (is_finished()) {
        return;
    }
    if (m_input.is_busy()) {
        m_input.update();
        return;
    }
    if (std::chrono::steady_clock::now() > m_deadline) {
        fail(m_status.empty() ? "out of time" : fmt::format("out of time, {}", m_status));
        return;
    }
    if (m_context.menu_window.get_game().has_request()) {
        m_status = "the session is not replaced yet";
        return;
    }
    if (m_context.menu_window.get_game().get_control().is_busy()) {
        m_status = "a command has no result";
        return;
    }
    Step_state state = Step_state::failed;
    try {
        state = run_step(m_steps.front());
    } catch (const nlohmann::json::exception& e) {
        m_status = e.what();
    }
    if (m_has_failed) {
        return;
    }
    if (state == Step_state::failed) {
        fail(m_status);
        return;
    }
    if (state == Step_state::done) {
        m_steps.pop_front();
        begin_step();
    }
    m_input.update();
}

auto Input_script::run_step(const nlohmann::json& step) -> Step_state
{
    if (step.contains("host"      )) { return run_host      (step.at("host"      )); }
    if (step.contains("join"      )) { return run_join      (step.at("join"      )); }
    if (step.contains("wait"      )) { return run_wait      (step.at("wait"      )); }
    if (step.contains("click"     )) { return run_click     (step.at("click"     )); }
    if (step.contains("enter"     )) { return run_enter     (step.at("enter"     )); }
    if (step.contains("drag_item" )) { return run_drag_item (step.at("drag_item" )); }
    if (step.contains("paste"     )) { return run_paste     (step.at("paste"     )); }
    if (step.contains("load_clipboard")) { return run_load_clipboard(step.at("load_clipboard")); }
    if (step.contains("save_clipboard")) { return run_save_clipboard(step.at("save_clipboard")); }
    if (step.contains("click_hex" )) { return run_click_hex (step.at("click_hex" )); }
    if (step.contains("point_hex" )) { return run_point_hex (step.at("point_hex" )); }
    if (step.contains("map_view"  )) { return run_map_view  (step.at("map_view"  )); }
    if (step.contains("map_sprites")) { return run_map_sprites(step.at("map_sprites")); }
    if (step.contains("map_markers")) { return run_map_markers(step.at("map_markers")); }
    if (step.contains("tile_set"   )) { return run_tile_set   (step.at("tile_set"   )); }
    if (step.contains("point_map" )) { return run_point_map (step.at("point_map" )); }
    if (step.contains("click_map" )) { return run_click_map (step.at("click_map" )); }
    if (step.contains("drag_map"  )) { return run_drag_map  (step.at("drag_map"  )); }
    if (step.contains("wheel"     )) { return run_wheel     (step.at("wheel"     )); }
    if (step.contains("key"       )) { return run_key       (step.at("key"       )); }
    if (step.contains("hold_shift")) { return run_hold_shift(step.at("hold_shift")); }
    if (step.contains("presentation_time")) { return run_presentation_time(step.at("presentation_time")); }
    if (step.contains("screenshot")) { return run_screenshot(step.at("screenshot")); }
    if (step.contains("view"      )) { return run_view      (step.at("view"      )); }
    if (step.contains("replay_to" )) { return run_replay_to (step.at("replay_to" )); }
    if (step.contains("open_recording")) { return run_open_recording(step.at("open_recording")); }
    if (step.contains("continue"      )) { return run_continue      (step.at("continue"      )); }
    if (step.contains("drag_timeline" )) { return run_drag_timeline (step.at("drag_timeline" )); }
    if (step.contains("quit"      )) { m_steps.resize(1); return Step_state::done; }
    if (step.contains("run")) {
        return run_run(step.at("run"));
    }
    m_status = "there is no such step";
    return Step_state::failed;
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
    if (arguments.contains("parameters")) {
        Game_parameters parameters = host_window.get_parameters();
        read_parameters(arguments.at("parameters"), parameters);
        host_window.set_parameters(parameters);
    }
    host_window.open_lobby();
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
    if (name == "item") {
        return find_item(value).has_value();
    }
    if (name == "state") {
        return value.get<std::string>() == ((session != nullptr) ? c_str(session->get_session_state()) : "none");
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
    fail(fmt::format("there is no condition {}", name));
    return false;
}

auto Input_script::run_wait(const nlohmann::json& conditions) -> Step_state
{
    for (const auto& [name, value] : conditions.items()) {
        if (!is_condition_met(name, value)) {
            m_status = fmt::format("waiting for {}", name);
            return Step_state::running;
        }
    }
    return Step_state::done;
}

auto Input_script::find_record_now(const nlohmann::json& arguments) const -> const erhe::imgui::Item_record*
{
    const bool                              is_label_only = arguments.is_string();
    const std::string                       label         = is_label_only ? arguments.get<std::string>() : arguments.at("item").get<std::string>();
    const std::string                       window_name   = is_label_only ? std::string{} : arguments.value("window", "");
    int                                     index         = is_label_only ? 0 : arguments.value("index", 0);
    const erhe::imgui::Imgui_item_recorder& recorder      = m_context.imgui_host.get_item_recorder();
    const ImGuiContext&                     imgui_context = *m_context.imgui_host.get_imgui_context();
    for (const erhe::imgui::Item_record& record : recorder.get_records()) {
        const bool is_usable =
            ((record.status_flags & ImGuiItemStatusFlags_Visible) != 0) &&
            ((record.item_flags & ImGuiItemFlags_Disabled) == 0);
        if (!is_usable || (get_shown_label(recorder.get_label(record)) != label)) {
            continue;
        }
        if (!window_name.empty() && !is_in_window(find_window(imgui_context, record.window_id), window_name)) {
            continue;
        }
        if (index == 0) {
            return &record;
        }
        --index;
    }
    return nullptr;
}

auto Input_script::find_item_now(const nlohmann::json& arguments) const -> std::optional<glm::vec2>
{
    const erhe::imgui::Item_record* const record = find_record_now(arguments);
    if (record == nullptr) {
        return std::nullopt;
    }
    const float across = arguments.is_object() ? arguments.value("across", 0.5f) : 0.5f; // of the width; the row of a table has other items in its middle
    return glm::vec2{record->x0 + (across * (record->x1 - record->x0)), 0.5f * (record->y0 + record->y1)};
}

auto Input_script::list_items(const Item_filter filter) const -> nlohmann::json
{
    const erhe::imgui::Imgui_item_recorder& recorder = m_context.imgui_host.get_item_recorder();
    nlohmann::json                          items    = nlohmann::json::array();
    for (const erhe::imgui::Item_record& record : recorder.get_records()) {
        if ((filter == Item_filter::disabled) && ((record.item_flags & ImGuiItemFlags_Disabled) == 0)) {
            continue;
        }
        const ImGuiWindow* const window = find_window(*m_context.imgui_host.get_imgui_context(), record.window_id);
        const std::string_view   label  = get_shown_label(recorder.get_label(record));
        if ((window != nullptr) && !label.empty()) {
            items.push_back(nlohmann::json::array({get_shown_label(window->RootWindow->Name), label}));
        }
    }
    return items;
}

auto Input_script::find_item(const nlohmann::json& arguments) -> std::optional<glm::vec2>
{
    if (m_item_phase == Item_phase::record) {
        m_context.imgui_host.request_item_recording();
        m_item_phase = Item_phase::look;
        return std::nullopt;
    }
    m_item_phase = Item_phase::record;
    const std::optional<glm::vec2> previous_position = m_item_position;
    m_item_position = find_item_now(arguments);
    return (m_item_position == previous_position) ? m_item_position : std::nullopt;
}

auto Input_script::run_click(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    const std::optional<glm::vec2> position = find_item(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    m_input.click(position.value(), erhe::window::Mouse_button_left);
    return Step_state::done;
}

auto Input_script::run_drag_item(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    const std::optional<glm::vec2> position = find_item(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    m_input.drag(position.value(), position.value() + glm::vec2{arguments.at("by").get<float>(), 0.0f}, erhe::window::Mouse_button_left);
    return Step_state::done;
}

// Replaces the value of a text or number field
auto Input_script::run_enter(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    if (m_phase == 0) {
        const std::optional<glm::vec2> position = find_item(arguments);
        if (position.has_value()) {
            m_input.click(position.value(), erhe::window::Mouse_button_left, imgui_shortcut_modifier);
            m_phase = 1;
        }
        return Step_state::running;
    }
    if (m_phase == 1) {
        m_input.press_key(erhe::window::Key_a, imgui_shortcut_modifier);
        m_phase = 2;
        return Step_state::running;
    }
    if (m_phase == 2) {
        m_input.enter_text(arguments.at("text").get<std::string>());
        m_phase = 3;
        return Step_state::running;
    }
    m_input.press_key(erhe::window::Key_enter);
    return Step_state::done;
}

// Replaces the value of a text field with the clipboard; the log does not tell the text, unlike with run_enter()
auto Input_script::run_paste(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    if (m_phase == 0) {
        const std::optional<glm::vec2> position = find_item(arguments);
        if (position.has_value()) {
            m_input.click(position.value(), erhe::window::Mouse_button_left);
            m_phase = 1;
        }
        return Step_state::running;
    }
    if (m_phase == 1) {
        m_input.press_key(erhe::window::Key_a, imgui_shortcut_modifier);
        m_phase = 2;
        return Step_state::running;
    }
    m_input.press_key(erhe::window::Key_v, imgui_shortcut_modifier);
    return Step_state::done;
}

auto Input_script::run_load_clipboard(const nlohmann::json& arguments) -> Step_state
{
    std::ifstream     file{arguments.get<std::string>()};
    const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    if (!file.is_open()) {
        m_status = "the file could not be read";
        return Step_state::failed;
    }
    ImGuiContext* const previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(m_context.imgui_host.get_imgui_context());
    ImGui::SetClipboardText(text.c_str());
    ImGui::SetCurrentContext(previous);
    return Step_state::done;
}

auto Input_script::run_save_clipboard(const nlohmann::json& arguments) -> Step_state
{
    ImGuiContext* const previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(m_context.imgui_host.get_imgui_context());
    const char* const text = ImGui::GetClipboardText();
    ImGui::SetCurrentContext(previous);
    std::ofstream file{arguments.get<std::string>()};
    file << ((text != nullptr) ? text : "");
    file.close();
    m_status = "the file could not be written";
    return file.good() ? Step_state::done : Step_state::failed;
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
        sprites.push_back(
            Map_sprite{
                .position     = Tile_coordinate{sprite.at("x").get<coordinate_t>(), sprite.at("y").get<coordinate_t>()},
                .texel_offset = glm::vec2{sprite.at("offset").at(0).get<float>(), sprite.at("offset").at(1).get<float>()},
                .shape        = Pixel_coordinate{sprite.at("shape").at(0).get<pixel_t>(), sprite.at("shape").at(1).get<pixel_t>()},
                .opacity      = sprite.value("opacity", 1.0f)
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

auto Input_script::run_wheel(const nlohmann::json& arguments) -> Step_state
{
    m_input.wheel(arguments.get<float>());
    return Step_state::done;
}

auto Input_script::run_hold_shift(const nlohmann::json& arguments) -> Step_state
{
    m_input.hold_shift(arguments.get<bool>() ? erhe::window::Key_modifier_bit_shift : 0);
    return Step_state::done;
}

auto Input_script::run_key(const nlohmann::json& arguments) -> Step_state
{
    const erhe::window::Keycode key = erhe::window::keycode_from_string(arguments.get<std::string>());
    if (key == erhe::window::Key_unknown) {
        m_status = "there is no such key";
        return Step_state::failed;
    }
    m_input.press_key(key);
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

auto Input_script::run_screenshot(const nlohmann::json& arguments) -> Step_state
{
    if (m_phase < screenshot_settle_frames) {
        ++m_phase;
        return Step_state::running;
    }
    m_status = "the screenshot could not be written";
    return m_context.write_screenshot(arguments.get<std::string>()) ? Step_state::done : Step_state::failed;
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
    std::filesystem::path       partial_path = path;
    partial_path += ".partial";
    nlohmann::json       summary       = make_view_summary(m_context.menu_window.get_game());
    summary["items"]          = list_items(Item_filter::all);
    summary["disabled_items"] = list_items(Item_filter::disabled);
    summary["map_window"] = make_map_window_summary(m_context.map_window);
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
    {
        std::ofstream file{partial_path};
        file << summary.dump(1, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
        if (!file.good()) {
            m_status = "the file could not be written";
            return Step_state::failed;
        }
    }
    std::error_code error;
    std::filesystem::rename(partial_path, path, error);
    m_status = error.message();
    return error ? Step_state::failed : Step_state::done;
}

auto Input_script::run_run(const nlohmann::json& arguments) -> Step_state
{
    const std::string path = arguments.get<std::string>();
    std::error_code   error;
    if (!std::filesystem::exists(path, error)) {
        m_status = "waiting for the file";
        return Step_state::running;
    }
    const nlohmann::json step = std::move(m_steps.front());
    m_steps.pop_front();
    const bool is_loaded = load_steps(path);
    m_steps.push_front(step); // removed when this step is done
    return is_loaded ? Step_state::done : Step_state::failed;
}

} // namespace hextiles
