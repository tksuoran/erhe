#include "game/game_play.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "scene/animation_physics_exclusivity.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/fly_camera_tool.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_commands/state.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <mutex>

namespace editor {

namespace {

[[nodiscard]] auto camera_of_view(const std::shared_ptr<Viewport_scene_view>& view, const Scene_root& scene_root) -> std::shared_ptr<erhe::scene::Camera>
{
    if (!view || (view->get_scene_root().get() != &scene_root)) {
        return {};
    }
    return view->get_camera();
}

} // anonymous namespace

Game_move_command::Game_move_command(erhe::commands::Commands& commands, Game_play& game_play, const std::string_view name, const Player_move move)
    : Command    {commands, name}
    , m_game_play{game_play}
    , m_move     {move}
{
}

auto Game_move_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    return m_game_play.on_move(m_move, input.variant.button_pressed ? Key_state::pressed : Key_state::released);
}

auto Game_move_command::is_focus_only() const -> bool
{
    return true;
}

Game_jump_command::Game_jump_command(erhe::commands::Commands& commands, Game_play& game_play)
    : Command    {commands, "Game.jump"}
    , m_game_play{game_play}
{
}

auto Game_jump_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    return m_game_play.on_jump(input.variant.button_pressed ? Key_state::pressed : Key_state::released);
}

auto Game_jump_command::is_focus_only() const -> bool
{
    return true;
}

Game_look_command::Game_look_command(erhe::commands::Commands& commands, Game_play& game_play)
    : Command    {commands, "Game.look"}
    , m_game_play{game_play}
{
}

void Game_look_command::try_ready()
{
    if (m_game_play.try_ready_look()) {
        set_ready();
        m_game_play.begin_cursor_hold();
    }
}

auto Game_look_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    // The drag binding makes the command active on the first motion.
    if (get_command_state() != erhe::commands::State::Active) {
        return false;
    }
    const glm::vec2 value = input.variant.vector2.relative_value;
    return m_game_play.on_look(value.x, value.y);
}

void Game_look_command::on_inactive()
{
    m_game_play.end_cursor_hold();
}

auto Game_look_command::is_focus_only() const -> bool
{
    return true;
}

Game_toggle_play_command::Game_toggle_play_command(erhe::commands::Commands& commands, Game_play& game_play)
    : Command    {commands, "Game.toggle_play"}
    , m_game_play{game_play}
{
}

auto Game_toggle_play_command::try_call() -> bool
{
    m_game_play.toggle_play();
    return true;
}

Game_play::Game_play(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus)
    : m_commands             {commands}
    , m_context              {context}
    , m_move_forward_command {commands, *this, "Game.move_forward",  Player_move::forward}
    , m_move_backward_command{commands, *this, "Game.move_backward", Player_move::backward}
    , m_move_left_command    {commands, *this, "Game.move_left",     Player_move::left}
    , m_move_right_command   {commands, *this, "Game.move_right",    Player_move::right}
    , m_jump_command         {commands, *this}
    , m_look_command         {commands, *this}
    , m_toggle_play_command  {commands, *this}
{
    set_description("Game");

    commands.register_command(&m_move_forward_command);
    commands.register_command(&m_move_backward_command);
    commands.register_command(&m_move_left_command);
    commands.register_command(&m_move_right_command);
    commands.register_command(&m_jump_command);
    commands.register_command(&m_look_command);
    commands.register_command(&m_toggle_play_command);

    using Button_trigger = erhe::commands::Button_trigger;
    commands.bind_command_to_key(&m_move_forward_command,  erhe::window::Key_w,     Button_trigger::Any);
    commands.bind_command_to_key(&m_move_backward_command, erhe::window::Key_s,     Button_trigger::Any);
    commands.bind_command_to_key(&m_move_left_command,     erhe::window::Key_a,     Button_trigger::Any);
    commands.bind_command_to_key(&m_move_right_command,    erhe::window::Key_d,     Button_trigger::Any);
    commands.bind_command_to_key(&m_jump_command,          erhe::window::Key_space, Button_trigger::Any);
    commands.bind_command_to_mouse_drag(&m_look_command, erhe::window::Mouse_button_right, false, 0);
    commands.bind_command_to_key(&m_toggle_play_command, erhe::window::Key_f6, Button_trigger::Button_pressed);
    commands.bind_command_to_menu(&m_toggle_play_command, "Game.Play or Stop");

    m_move_forward_command .set_host(this);
    m_move_backward_command.set_host(this);
    m_move_left_command    .set_host(this);
    m_move_right_command   .set_host(this);
    m_jump_command         .set_host(this);
    m_look_command         .set_host(this);
    m_toggle_play_command  .set_host(this);

    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            const std::shared_ptr<Scene_root> scene_root = m_scene.lock();
            if (scene_root && (message.scene_root == scene_root)) {
                end_player_play(Camera_return::drop);
            }
        }
    );
    // A key released while ImGui has the keyboard never reaches the commands: the controls end where the fly camera's do.
    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [this](Hover_scene_view_message&) {
            release_held_controls();
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            const std::shared_ptr<erhe::scene::Node> camera_node = m_camera_node.lock();
            if (camera_node && message.removed->lookup.contains(camera_node.get())) {
                m_camera_node.reset();
            }
        }
    );
}

Game_play::~Game_play() noexcept
{
    // shutdown() ended the player's side while every part was alive; the commands it walks are gone by now.
    ERHE_VERIFY(m_scene.expired() && (m_commands.get_input_focus_host() != this));
}

void Game_play::shutdown()
{
    end_player_play(Camera_return::drop);
}

void Game_play::on_player_moved()
{
    update_follow_camera();
}

void Game_play::on_play_abandoned()
{
    end_player_play(Camera_return::drop);
}

void Game_play::release_held_controls()
{
    if (m_scene.expired()) {
        return;
    }
    const bool held = m_controls.move_forward || m_controls.move_backward || m_controls.move_left || m_controls.move_right;
    m_jump_held = false;
    if (!held) {
        return;
    }
    m_controls.move_forward  = false;
    m_controls.move_backward = false;
    m_controls.move_left     = false;
    m_controls.move_right    = false;
    push_controls();
}

auto Game_play::is_player_scene(const Scene_root& scene_root) const -> bool
{
    const std::shared_ptr<Scene_root> player_scene = m_scene.lock();
    return player_scene.get() == &scene_root;
}

auto Game_play::has_input_focus() const -> bool
{
    return m_commands.get_input_focus_host() == this;
}

auto Game_play::play(Scene_root& scene_root, const Play_options& options) -> Scene_play_result
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    const erhe::scene::Node* const player = options.player;
    if (player != nullptr) {
        Scene_play_result refused{};
        const std::shared_ptr<Scene_root> player_scene = m_scene.lock();
        if (player_scene) {
            refused.refusal = fmt::format("the player plays in '{}'; stop it first", player_scene->get_name());
            return refused;
        }
        if (scene_root.get_scene_characters().find_character_node(player->get_id()) != player) {
            refused.refusal = fmt::format("node '{}' is not a character of the scene", player->get_name());
            return refused;
        }
        if (!player->is_active()) {
            refused.refusal = fmt::format("the player '{}' is not active", player->get_name());
            return refused;
        }
        refused.refusal = get_camera_refusal(scene_root);
        if (!refused.refusal.empty()) {
            return refused;
        }
    }

    const Scene_play_result result = play_scene(m_context, scene_root, options);
    if (!result.started || (player == nullptr)) {
        return result;
    }

    Scene_characters&  characters = scene_root.get_scene_characters();
    Character_state    state{};
    Character_settings settings{};
    static_cast<void>(characters.get_player_state(state, settings));
    m_scene = scene_root.weak_from_this();
    m_follow_camera.reset(state.yaw);
    m_controls            = Player_controls{};
    m_controls.camera_yaw = m_follow_camera.get_yaw();
    m_jump_held           = false;
    push_controls();
    take_camera(scene_root);
    characters.set_play_observer(this);
    m_commands.set_input_focus_host(this);
    if (m_context.fly_camera_tool != nullptr) {
        m_context.fly_camera_tool->suspend_camera_control();
    }
    update_follow_camera();
    log_game->info("'{}' plays as the player in '{}' (driver {}, round {})", player->get_name(), scene_root.get_name(), c_str(options.player_driver), (options.round == Round_rules::on) ? "on" : "off");
    return result;
}

auto Game_play::stop(Scene_root& scene_root, const Play_end end) -> Scene_stop_result
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    const Scene_stop_result result = stop_scene(m_context, scene_root, end);
    if (result.refusal.empty() && is_player_scene(scene_root)) {
        end_player_play(Camera_return::restore);
    }
    return result;
}

void Game_play::toggle_play()
{
    const std::shared_ptr<Scene_root> player_scene = m_scene.lock();
    if (player_scene) {
        const Scene_stop_result stopped = stop(*player_scene.get(), Play_end::revert);
        if (!stopped.refusal.empty()) {
            log_game->warn("Stop of '{}' refused: {}", player_scene->get_name(), stopped.refusal);
        }
        return;
    }
    std::shared_ptr<Viewport_scene_view> scene_view = (m_context.scene_views != nullptr) ? m_context.scene_views->hover_scene_view() : std::shared_ptr<Viewport_scene_view>{};
    if (!scene_view && (m_context.scene_views != nullptr)) {
        scene_view = m_context.scene_views->last_scene_view();
    }
    const std::shared_ptr<Scene_root> scene_root = scene_view ? scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
    if (!scene_root) {
        log_game->warn("Play refused: no viewport shows a scene");
        return;
    }
    erhe::scene::Node* const player = scene_root->get_scene_characters().get_first_player_node();
    if (player == nullptr) {
        log_game->warn("Play of '{}' refused: the scene has no character of kind player", scene_root->get_name());
        return;
    }
    const Scene_play_result played = play(*scene_root.get(), Play_options{.player = player});
    if (!played.started) {
        log_game->warn("Play of '{}' refused: {}", scene_root->get_name(), played.refusal);
    }
}

auto Game_play::find_play_camera(const Scene_root& scene_root) const -> std::shared_ptr<erhe::scene::Camera>
{
    if (m_context.scene_views == nullptr) {
        return {};
    }
    // The hovered viewport of the scene, else the last hovered one, else the first viewport that shows it.
    std::shared_ptr<erhe::scene::Camera> camera = camera_of_view(m_context.scene_views->hover_scene_view(), scene_root);
    if (!camera) {
        camera = camera_of_view(m_context.scene_views->last_scene_view(), scene_root);
    }
    for (const std::shared_ptr<Viewport_scene_view>& view : m_context.scene_views->get_viewport_scene_views()) {
        if (!camera) {
            camera = camera_of_view(view, scene_root);
        }
    }
    return camera;
}

auto Game_play::get_camera_refusal(const Scene_root& scene_root) const -> std::string
{
    const std::shared_ptr<erhe::scene::Camera> camera  = find_play_camera(scene_root);
    const std::shared_ptr<Content_library>     library = scene_root.get_content_library();
    if (!camera || !library) {
        return {};
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
    const erhe::scene::Animation* const animation = find_animation_of_node(library->get_all<erhe::scene::Animation>(), *camera, Channel_scope::transform);
    return (animation != nullptr)
        ? fmt::format("animation '{}' moves the viewport's camera '{}', which follows the player; show another camera", animation->get_name(), camera->get_name())
        : std::string{};
}

void Game_play::take_camera(Scene_root& scene_root)
{
    const std::shared_ptr<erhe::scene::Camera> camera = find_play_camera(scene_root);
    if (!camera) {
        m_camera_node.reset();
        log_game->info("play '{}': no viewport shows the scene, the follow camera drives no camera", scene_root.get_name());
        return;
    }
    m_camera_node             = camera;
    m_camera_parent_from_node = camera->parent_from_node_transform();
}

void Game_play::end_player_play(const Camera_return camera_return)
{
    const std::shared_ptr<erhe::scene::Node> camera_node = m_camera_node.lock();
    if (camera_node && (camera_return == Camera_return::restore)) {
        camera_node->set_parent_from_node(m_camera_parent_from_node);
    }
    m_camera_node.reset();
    // A closed scene can outlive this part: it keeps no pointer to it.
    const std::shared_ptr<Scene_root> scene_root = m_scene.lock();
    if (scene_root) {
        scene_root->get_scene_characters().set_play_observer(nullptr);
    }
    m_scene.reset();
    m_controls  = Player_controls{};
    m_jump_held = false;
    m_has_pose  = false;
    // The one place the focus goes back, keyed on the focus itself.
    if (m_commands.get_input_focus_host() == this) {
        m_commands.set_input_focus_host(nullptr);
        if (m_context.fly_camera_tool != nullptr) {
            m_context.fly_camera_tool->resume_camera_control();
        }
    }
}

void Game_play::push_controls()
{
    const std::shared_ptr<Scene_root> scene_root = m_scene.lock();
    if (scene_root) {
        static_cast<void>(scene_root->get_scene_characters().set_player_controls(m_controls));
    }
    m_controls.jump_pressed = false;
}

void Game_play::update_follow_camera()
{
    const std::shared_ptr<Scene_root> scene_root = m_scene.lock();
    if (!scene_root || !scene_root->has_physics_world()) {
        return;
    }
    // A navigation build reads the scene from a worker: the camera node stays as it is, as the fly camera's does.
    if ((m_context.scene_save_service != nullptr) && m_context.scene_save_service->is_read_only(*scene_root.get())) {
        return;
    }
    Character_state    state{};
    Character_settings settings{};
    if (!scene_root->get_scene_characters().get_player_state(state, settings)) {
        return;
    }
    m_follow_camera.compute_pose(scene_root->get_physics_world(), state.position, settings.height, m_pose);
    m_has_pose = true;
    const std::shared_ptr<erhe::scene::Node> camera_node = m_camera_node.lock();
    if (camera_node) {
        const glm::vec3 world_scale = camera_node->world_from_node_transform().get_scale();
        camera_node->set_world_from_node(erhe::scene::Trs_transform{m_pose.position, m_pose.rotation, world_scale});
    }
}

auto Game_play::get_follow_camera(Follow_camera_report& out_report) const -> bool
{
    if (!m_has_pose) {
        return false;
    }
    const std::shared_ptr<erhe::scene::Node> camera_node = m_camera_node.lock();
    out_report.camera_node_id   = camera_node ? std::optional<std::size_t>{camera_node->get_id()} : std::optional<std::size_t>{};
    out_report.pose             = m_pose;
    out_report.yaw              = m_follow_camera.get_yaw();
    out_report.pitch            = m_follow_camera.get_pitch();
    out_report.full_boom_length = m_follow_camera.get_settings().boom_length;
    return true;
}

auto Game_play::on_move(const Player_move move, const Key_state key_state) -> bool
{
    if (m_scene.expired()) {
        return false;
    }
    const bool pressed = (key_state == Key_state::pressed);
    switch (move) {
        case Player_move::forward:  m_controls.move_forward  = pressed; break;
        case Player_move::backward: m_controls.move_backward = pressed; break;
        case Player_move::left:     m_controls.move_left     = pressed; break;
        case Player_move::right:    m_controls.move_right    = pressed; break;
        default: break;
    }
    push_controls();
    return true;
}

auto Game_play::on_jump(const Key_state key_state) -> bool
{
    if (m_scene.expired()) {
        return false;
    }
    const bool pressed = (key_state == Key_state::pressed);
    if (pressed && !m_jump_held) {
        m_controls.jump_pressed = true;
        push_controls();
    }
    m_jump_held = pressed;
    return true;
}

auto Game_play::try_ready_look() -> bool
{
    return !m_scene.expired() && (m_context.scene_views != nullptr) && static_cast<bool>(m_context.scene_views->hover_scene_view());
}

auto Game_play::on_look(const float dx, const float dy) -> bool
{
    if (m_scene.expired()) {
        return false;
    }
    m_follow_camera.look(dx, dy);
    m_controls.camera_yaw = m_follow_camera.get_yaw();
    push_controls();
    update_follow_camera();
    return true;
}

void Game_play::draw_hud(const Viewport_scene_view& viewport_scene_view) const
{
    const std::shared_ptr<Scene_root> scene_root = m_scene.lock();
    if (!scene_root || (viewport_scene_view.get_scene_root().get() != scene_root.get())) {
        return;
    }
    // Read where it is drawn: the round's state is the system's, no copy is kept here.
    const Round_report round = scene_root->get_scene_characters().get_round_report();
    if (round.state == Round_state::none) {
        return;
    }
    std::array<char, 128> status{};
    const fmt::format_to_n_result<char*> formatted = fmt::format_to_n(
        status.data(), status.size() - 1, "Pickups {} / {}   Left {}   Caught {}",
        round.score, round.pickup_count, round.pickups_left, round.caught_count
    );
    *formatted.out = '\0';
    const char* const message = (round.state == Round_state::won)
        ? "All pickups collected - you win! F6 stops; play again for a new round"
        : "Collect the pickups; a bot's touch sends you back to the start";

    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    const float  font_size = ImGui::GetFontSize();
    const float  padding   = 0.5f * font_size;
    const ImVec2 window    = ImGui::GetWindowPos();
    const ImVec2 origin{window.x + padding, window.y + padding + (2.0f * font_size)};
    const float  width     = std::max(ImGui::CalcTextSize(status.data()).x, ImGui::CalcTextSize(message).x) + (2.0f * padding);
    const float  height    = (2.0f * font_size) + (3.0f * padding);
    draw_list->AddRectFilled(origin, ImVec2{origin.x + width, origin.y + height}, IM_COL32(0, 0, 0, 160), 0.25f * font_size);
    const ImU32 status_color  = IM_COL32(255, 255, 255, 255);
    const ImU32 message_color = (round.state == Round_state::won) ? IM_COL32(120, 255, 120, 255) : IM_COL32(220, 220, 220, 255);
    draw_list->AddText(ImVec2{origin.x + padding, origin.y + padding}, status_color, status.data());
    draw_list->AddText(ImVec2{origin.x + padding, origin.y + (2.0f * padding) + font_size}, message_color, message);
}

void Game_play::begin_cursor_hold()
{
    const std::shared_ptr<Viewport_scene_view> scene_view = (m_context.scene_views != nullptr) ? m_context.scene_views->hover_scene_view() : std::shared_ptr<Viewport_scene_view>{};
    if (scene_view && !m_context.OpenXR) {
        scene_view->request_cursor_relative_hold(true);
    }
}

void Game_play::end_cursor_hold()
{
    const std::shared_ptr<Viewport_scene_view> scene_view = (m_context.scene_views != nullptr) ? m_context.scene_views->hover_scene_view() : std::shared_ptr<Viewport_scene_view>{};
    if (scene_view && !m_context.OpenXR) {
        scene_view->request_cursor_relative_hold(false);
    }
}

} // namespace editor
