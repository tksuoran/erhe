#include "scene/scene_play_controls.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "editor_log.hpp"
#include "game/game_play.hpp"
#include "game/scene_characters.hpp"
#include "scene/scene_exclusivity.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "windows/armed_accent.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_imgui/flow_toolbar.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

// #include "IconsMaterialDesignIcons.h" defines data, so only the glyphs used here are copied.
#define ICON_MDI_PLAY    "\xf3\xb0\x90\x8a" // U+F040A
#define ICON_MDI_RESTORE "\xf3\xb0\xa6\x9b" // U+F099B
#define ICON_MDI_STOP    "\xf3\xb0\x93\x9b" // U+F04DB

namespace editor {

namespace {

enum class Control_enable : unsigned int { enabled = 0, disabled };
enum class Control_accent : unsigned int { none = 0, playing };

class Control_labels
{
public:
    const char* icon   {nullptr};
    const char* text   {nullptr};
    const char* tooltip{nullptr};
};

[[nodiscard]] auto has_player(Scene_root& scene_root) -> bool
{
    return scene_root.get_scene_characters().get_player_node_id().has_value();
}

} // anonymous namespace

Physics_toggle_play_command::Physics_toggle_play_command(erhe::commands::Commands& commands, Scene_play_controls& controls)
    : Command    {commands, "Physics.toggle_play"}
    , m_controls{controls}
{
}

auto Physics_toggle_play_command::try_call() -> bool
{
    m_controls.toggle_play();
    return true;
}

Physics_revert_command::Physics_revert_command(erhe::commands::Commands& commands, Scene_play_controls& controls)
    : Command    {commands, "Physics.revert"}
    , m_controls{controls}
{
}

auto Physics_revert_command::try_call() -> bool
{
    m_controls.revert();
    return true;
}

Scene_play_controls::Scene_play_controls(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus)
    : m_context            {context}
    , m_toggle_play_command{commands, *this}
    , m_revert_command     {commands, *this}
{
    commands.register_command(&m_toggle_play_command);
    commands.register_command(&m_revert_command);
    // The modifier masks keep the bare F6 of Game.toggle_play from taking these (Commands dispatches masked bindings first).
    commands.bind_command_to_key(&m_toggle_play_command, erhe::window::Key_f6, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_key(&m_revert_command,      erhe::window::Key_f6, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl | erhe::window::Key_modifier_bit_shift);
    commands.bind_command_to_menu(&m_toggle_play_command, "Physics.Play or Stop");
    commands.bind_command_to_menu(&m_revert_command,      "Physics.Revert");

    m_scene_play_subscription = app_message_bus.scene_play.subscribe(
        [this](Scene_play_message&) {
            rebuild_status_text();
        }
    );
    m_scene_exclusivity_subscription = app_message_bus.scene_exclusivity.subscribe(
        [this](Scene_exclusivity_message& message) {
            const std::shared_ptr<Scene_root> scene_root = message.scene_root.lock();
            if (scene_root) {
                scene_root->get_scene_exclusivity().on_update_requested(m_context);
            }
        }
    );
}

auto Scene_play_controls::get_status_text() const -> const std::string&
{
    return m_status_text;
}

void Scene_play_controls::rebuild_status_text()
{
    m_status_text.clear();
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        if (!scene_root->get_scene_play().is_playing()) {
            continue;
        }
        if (!m_status_text.empty()) {
            m_status_text += ", ";
        }
        m_status_text += fmt::format("{}: {}", has_player(*scene_root) ? "Game" : "Physics", scene_root->get_name());
    }
}

auto Scene_play_controls::pick_scene_root() const -> std::shared_ptr<Scene_root>
{
    if (m_context.scene_views == nullptr) {
        return {};
    }
    std::shared_ptr<Viewport_scene_view> scene_view = m_context.scene_views->hover_scene_view();
    if (!scene_view) {
        scene_view = m_context.scene_views->last_scene_view();
    }
    return scene_view ? scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
}

void Scene_play_controls::play(Scene_root& scene_root)
{
    const Scene_play_result result = play_scene(m_context, scene_root, Play_options{});
    if (!result.started) {
        log_game->warn("Play of '{}' refused: {}", scene_root.get_name(), result.refusal);
    }
}

void Scene_play_controls::stop(Scene_root& scene_root, const Play_end end)
{
    const Scene_stop_result result = m_context.game_play->stop(scene_root, end);
    if (!result.refusal.empty()) {
        log_game->warn("Stop of '{}' refused: {}", scene_root.get_name(), result.refusal);
    }
}

void Scene_play_controls::toggle_play()
{
    const std::shared_ptr<Scene_root> scene_root = pick_scene_root();
    if (!scene_root) {
        log_game->warn("Play refused: no viewport shows a scene");
        return;
    }
    if (!scene_root->get_scene_play().is_playing()) {
        play(*scene_root.get());
        return;
    }
    stop(*scene_root.get(), has_player(*scene_root.get()) ? Play_end::revert : Play_end::keep);
}

void Scene_play_controls::revert()
{
    const std::shared_ptr<Scene_root> scene_root = pick_scene_root();
    if (!scene_root) {
        log_game->warn("Revert refused: no viewport shows a scene");
        return;
    }
    if (!scene_root->get_scene_play().is_playing()) {
        log_game->warn("Revert of '{}' refused: the scene is not playing", scene_root->get_name());
        return;
    }
    stop(*scene_root.get(), Play_end::revert);
}

void Scene_play_controls::queue_play(const std::shared_ptr<Scene_root>& scene_root)
{
    // Click time is the ImGui phase; play_scene() runs in the prepare phase.
    m_context.imgui_windows->queue([this, weak_scene_root = std::weak_ptr<Scene_root>{scene_root}]() {
        const std::shared_ptr<Scene_root> scene = weak_scene_root.lock();
        if (scene && !scene->is_closed()) {
            play(*scene.get());
        }
    });
}

void Scene_play_controls::queue_stop(const std::shared_ptr<Scene_root>& scene_root, const Play_end end)
{
    m_context.imgui_windows->queue([this, end, weak_scene_root = std::weak_ptr<Scene_root>{scene_root}]() {
        const std::shared_ptr<Scene_root> scene = weak_scene_root.lock();
        if (scene && !scene->is_closed()) {
            stop(*scene.get(), end);
        }
    });
}

void Scene_play_controls::imgui(const std::shared_ptr<Scene_root>& scene_root, const Play_controls_style style)
{
    const erhe::imgui::Flow_item flow_item{"scene_play_controls"};
    ImGui::PushID("Scene_play_controls");
    ImFont*     icon_font = m_context.imgui_renderer->material_design_font();
    const float font_size =
        m_context.imgui_renderer->get_imgui_settings().scale_factor *
        m_context.imgui_renderer->get_imgui_settings().material_design_font_size;

    const auto button = [&](const Control_labels& labels, const Control_enable enable, const Control_accent accent, const char* disabled_reason) -> bool {
        const bool use_icon = (style == Play_controls_style::icons) && (icon_font != nullptr);
        ImGui::BeginDisabled(enable == Control_enable::disabled);
        if (accent == Control_accent::playing) {
            ImGui::PushStyleColor(ImGuiCol_Button,        c_armed_accent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, c_armed_accent_hovered);
        }
        if (use_icon) {
            ImGui::PushFont(icon_font, font_size);
        }
        const bool pressed = ImGui::Button(use_icon ? labels.icon : labels.text);
        if (use_icon) {
            ImGui::PopFont();
        }
        if (accent == Control_accent::playing) {
            ImGui::PopStyleColor(2);
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
            erhe::imgui::recorded_text((disabled_reason != nullptr) ? disabled_reason : labels.tooltip);
            ImGui::EndTooltip();
        }
        return pressed;
    };

    static constexpr Control_labels play_labels  {ICON_MDI_PLAY    "##physics_play",   "Play##physics_play",     "Physics play: simulate this scene from its present state. Stop keeps the result as one undo entry, Revert goes back."};
    static constexpr Control_labels stop_labels  {ICON_MDI_STOP    "##physics_stop",   "Stop##physics_stop",     "Stop the physics play and keep the result as one undo entry"};
    static constexpr Control_labels revert_labels{ICON_MDI_RESTORE "##physics_revert", "Revert##physics_revert", "Stop the physics play and give every node back its pose from the start of the play"};
    static constexpr Control_labels end_labels   {ICON_MDI_STOP    "##physics_stop",   "Stop##physics_stop",     "Stop the physics play of a game: the nodes go back to their pose from the start"};

    if (style == Play_controls_style::icons) {
        ImGui::TextUnformatted("Physics");
        ImGui::SameLine();
    }
    if (!scene_root) {
        static_cast<void>(button(play_labels, Control_enable::disabled, Control_accent::none, "no scene"));
    } else if (!scene_root->get_scene_play().is_playing()) {
        const char* const refusal = get_play_refusal(m_context, *scene_root.get(), Play_refusal_use::control);
        if (button(play_labels, (refusal != nullptr) ? Control_enable::disabled : Control_enable::enabled, Control_accent::none, refusal)) {
            queue_play(scene_root);
        }
    } else if (has_player(*scene_root.get())) {
        const char* const refusal = get_stop_refusal(m_context, *scene_root.get(), Play_end::revert);
        if (button(end_labels, (refusal != nullptr) ? Control_enable::disabled : Control_enable::enabled, Control_accent::playing, refusal)) {
            queue_stop(scene_root, Play_end::revert);
        }
    } else {
        const char* const keep_refusal = get_stop_refusal(m_context, *scene_root.get(), Play_end::keep);
        if (button(stop_labels, (keep_refusal != nullptr) ? Control_enable::disabled : Control_enable::enabled, Control_accent::playing, keep_refusal)) {
            queue_stop(scene_root, Play_end::keep);
        }
        ImGui::SameLine();
        const char* const revert_refusal = get_stop_refusal(m_context, *scene_root.get(), Play_end::revert);
        if (button(revert_labels, (revert_refusal != nullptr) ? Control_enable::disabled : Control_enable::enabled, Control_accent::playing, revert_refusal)) {
            queue_stop(scene_root, Play_end::revert);
        }
    }
    ImGui::PopID();
}

} // namespace editor
