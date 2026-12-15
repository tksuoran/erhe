#include "physics/physics_window.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "scene/scene_play_controls.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"

#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_profile/profile.hpp"

#include <imgui/imgui.h>

namespace editor
{

Physics_window::Physics_window(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows, App_context& app_context)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Physics", "physics"}
    , m_context                {app_context}
    , m_scene_settings_edit    {app_context}
{
}

void Physics_window::hidden()
{
    m_scene_settings_edit.commit();
}

void Physics_window::scene_settings_imgui(Scene_root& scene_root)
{
    Physics_config& physics = scene_root.get_scene_settings().physics;
    m_scene_settings_edit.begin(scene_root);
    const auto item = [this, &scene_root](const bool changed) { m_scene_settings_edit.item(scene_root, changed); };
    ImGui::Text("Scene: %s", scene_root.get_name().c_str());
    m_context.scene_play_controls->imgui(scene_root.shared_from_this(), Play_controls_style::text);
    ImGui::BeginDisabled(!physics.static_enable);
    item(ImGui::Checkbox("Physics enabled", &physics.dynamic_enable));
    // A playing scene simulates whatever the setting (App_scenes::is_simulating(), doc/editor/game.md "Play and stop").
    if (!physics.dynamic_enable && m_context.app_scenes->is_simulating(scene_root, physics)) {
        ImGui::SameLine();
        ImGui::TextDisabled("(simulates: it plays)");
    }
    item(ImGui::Checkbox("Debug draw", &physics.debug_draw));
    if (ImGui::CollapsingHeader("Wind")) {
        item(ImGui::Checkbox   ("Enable##wind",    &physics.wind_enable));
        item(ImGui::InputFloat3("Direction",       &physics.wind_direction.x));
        item(ImGui::SliderFloat("Speed",           &physics.wind_speed,          0.0f, 30.0f, "%.1f m/s"));
        item(ImGui::SliderFloat("Gust Amplitude",  &physics.wind_gust_amplitude, 0.0f, 15.0f, "%.1f m/s"));
        item(ImGui::SliderFloat("Gust Frequency",  &physics.wind_gust_frequency, 0.0f,  3.0f, "%.2f Hz"));
        item(ImGui::SliderFloat("Turbulence",      &physics.wind_turbulence,     0.0f,  1.0f, "%.2f"));
        item(ImGui::SliderFloat("Gust Wavelength", &physics.wind_wavelength,     0.1f, 50.0f, "%.1f m"));
    }
    ImGui::EndDisabled();
    m_scene_settings_edit.end();
    if (!physics.static_enable) {
        ImGui::TextDisabled("Static Enable is off in the scene's Physics settings");
    }
}

void Physics_window::imgui()
{
    ERHE_PROFILE_FUNCTION();

    // The window edits the scene of the last used viewport (doc/editor/physics.md).
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_context.scene_views->last_scene_view();
    const std::shared_ptr<Scene_root> scene_root = viewport_scene_view
        ? viewport_scene_view->get_scene_root()
        : m_context.app_scenes->get_single_scene_root();
    if (scene_root) {
        scene_settings_imgui(*scene_root);
    } else {
        ImGui::TextDisabled("No scene");
    }

    // Trigger (sensor) overlap events of the hovered / single scene,
    // collected by Scene_root from the physics world callbacks.
    {
        if (scene_root && ImGui::CollapsingHeader("Trigger Events")) {
            if (ImGui::Button("Clear")) {
                scene_root->clear_trigger_event_log();
            }
            ImGui::SameLine();
            ImGui::Text("%llu events", static_cast<unsigned long long>(scene_root->get_trigger_event_count()));
            ImGui::BeginChild("##trigger_events", ImVec2{0.0f, 200.0f}, ImGuiChildFlags_Borders);
            const std::deque<std::string>& trigger_event_log = scene_root->get_trigger_event_log();
            for (const std::string& line : trigger_event_log) {
                ImGui::TextUnformatted(line.c_str());
            }
            // Follow the newest entry while new events arrive.
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
            ImGui::EndChild();
        }
    }

    if (!m_context.developer_mode) {
        return;
    }

    for (const std::shared_ptr<Scene_root>& listed_scene_root : m_context.app_scenes->get_scene_roots()) {
        if (!ImGui::TreeNodeEx(listed_scene_root->get_name().c_str())) {
            continue;
        }

        // No physics world is created when physics is disabled (static_enable =
        // false); the scene then has no world to describe.
        if (!listed_scene_root->has_physics_world()) {
            ImGui::TextUnformatted("(physics disabled - no world)");
            ImGui::TreePop();
            continue;
        }

        const auto& physics_world = listed_scene_root->get_physics_world();
        const auto& debug_info = physics_world.describe();
        for (const auto& line : debug_info) {
            ImGui::TextUnformatted(line.c_str());
        }
        ImGui::TreePop();
    }

    if (!scene_root) {
        return;
    }
    // Physics disabled (static_enable = false) -> no world to edit.
    if (!scene_root->has_physics_world()) {
        return;
    }

    auto& physics_world = scene_root->get_physics_world();
    const auto gravity = physics_world.get_gravity();
    {
        float floats[3] = { gravity.x, gravity.y, gravity.z };
        ImGui::InputFloat3("Gravity", floats);
        glm::vec3 updated_gravity{ floats[0], floats[1], floats[2] };
        if (updated_gravity != gravity) {
            physics_world.set_gravity(updated_gravity);
        }
    }
}

}
