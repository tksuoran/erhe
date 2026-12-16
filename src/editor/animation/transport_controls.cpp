#include "animation/transport_controls.hpp"

#include "animation/animation_window.hpp"
#include "animation/frame_time.hpp"
#include "animation/scene_animation.hpp"
#include "windows/armed_accent.hpp"

#include "erhe_imgui/imgui_renderer.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace editor {

namespace {
constexpr ImVec4 c_active_button{0.20f, 0.42f, 0.62f, 1.0f};
}

auto transport_button(const erhe::imgui::Imgui_renderer& imgui_renderer, const char* const icon, const char* const tooltip) -> bool
{
    ImFont* const icon_font = imgui_renderer.material_design_font();
    bool          pressed   = false;
    if (icon_font != nullptr) {
        const erhe::imgui::Imgui_settings& settings = imgui_renderer.get_imgui_settings();
        ImGui::PushFont(icon_font, settings.scale_factor * settings.material_design_font_size);
        pressed = ImGui::Button(icon);
        ImGui::PopFont();
    } else {
        pressed = ImGui::Button(tooltip);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", tooltip);
    }
    return pressed;
}

auto loop_button(const erhe::imgui::Imgui_renderer& imgui_renderer, const Playback_loop loop) -> std::optional<Playback_loop>
{
    if (loop == Playback_loop::repeat) {
        return transport_button(imgui_renderer, c_icon_repeat, "Looping - press to play once") ? std::optional<Playback_loop>{Playback_loop::once} : std::nullopt;
    }
    return transport_button(imgui_renderer, c_icon_repeat_off, "Play once - press to loop") ? std::optional<Playback_loop>{Playback_loop::repeat} : std::nullopt;
}

auto time_field(const float time, const float start_time, const float end_time) -> std::optional<float>
{
    float edited = time;
    ImGui::SetNextItemWidth(c_time_field_width);
    const bool changed = ImGui::DragFloat("##time", &edited, 0.01f, start_time, end_time, "t = %.3f s", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Current time (drag to scrub)");
    }
    return changed ? std::optional<float>{edited} : std::nullopt;
}

auto frame_field(const float time, const float frame_rate, const float start_time, const float end_time) -> std::optional<float>
{
    // The range holds the whole frames of [start_time, end_time]; a range inside one frame holds that frame.
    const int first = static_cast<int>(std::ceil (static_cast<double>(start_time) * static_cast<double>(frame_rate) - 1.0e-6));
    const int last  = std::max(first, static_cast<int>(std::floor(static_cast<double>(end_time) * static_cast<double>(frame_rate) + 1.0e-6)));
    int       frame = static_cast<int>(get_nearest_frame(time, frame_rate));
    ImGui::SetNextItemWidth(c_frame_field_width);
    const bool changed = ImGui::DragInt("##frame", &frame, 0.25f, first, last, is_on_frame(time, frame_rate) ? "f %d" : "f ~%d", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Current frame at the frame rate (drag to scrub); ~ marks a time between two frames");
    }
    return changed ? std::optional<float>{get_frame_time(frame, frame_rate)} : std::nullopt;
}

auto snap_button(const erhe::imgui::Imgui_renderer& imgui_renderer, const Snapping snapping) -> bool
{
    const bool is_snapping = (snapping == Snapping::on);
    if (is_snapping) {
        ImGui::PushStyleColor(ImGuiCol_Button, c_active_button);
    }
    const bool pressed = transport_button(imgui_renderer, c_icon_magnet, is_snapping ? "Snapping is on (Ctrl while dragging inverts)" : "Snapping is off (Ctrl while dragging inverts)");
    if (is_snapping) {
        ImGui::PopStyleColor();
    }
    return pressed;
}

void next_toolbar_item(const float width)
{
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) {
        ImGui::NewLine();
    }
}

void speed_field(Scene_animation& playback)
{
    float speed = playback.get_speed();
    ImGui::SetNextItemWidth(c_speed_field_width);
    if (ImGui::DragFloat("##speed", &speed, 0.01f, -100.0f, 100.0f, "speed %.2fx", ImGuiSliderFlags_NoRoundToFormat)) {
        playback.set_speed(speed);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Playback speed; negative plays backwards");
    }
}

void autokey_combo(Animation_window& animation_window)
{
    // 3ds-Max-style red tint while armed
    const Autokey_mode mode  = animation_window.get_autokey_mode();
    const bool         armed = (mode != Autokey_mode::off);
    if (armed) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg,        c_armed_accent);
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, c_armed_accent_hovered);
    }
    ImGui::SetNextItemWidth(c_autokey_combo_width);
    if (ImGui::BeginCombo("##autokey", c_str(mode))) {
        const Autokey_mode modes[3] = {Autokey_mode::off, Autokey_mode::modified_paths, Autokey_mode::all_paths};
        for (const Autokey_mode candidate : modes) {
            if (ImGui::Selectable(c_str(candidate), candidate == mode)) {
                animation_window.set_autokey_mode(candidate);
            }
        }
        ImGui::EndCombo();
    }
    if (armed) {
        ImGui::PopStyleColor(2);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Autokey: key edited nodes at the current time when a transform edit ends.\n"
            "Modified keys only the changed paths (move -> translation); All keys T, R and S.\n"
            "Keys go into the animation the scene of the node plays; a scene without one takes none."
        );
    }
}

} // namespace editor
