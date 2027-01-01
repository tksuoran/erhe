#include "windows/status_line.hpp"

#include "ai_driver.hpp"
#include "app_context.hpp"
#include "scene/scene_play_controls.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_save_service.hpp"
#include "time.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>

namespace editor {

void Status_line::imgui(App_context& context)
{
    if ((context.context_window != nullptr) && (get_automated_test_mode(*context.context_window) == Automated_test_mode::on)) {
        const char* const text     = " AUTOMATED TEST MODE: user input is ignored ";
        const ImVec2      top_left = ImGui::GetCursorScreenPos();
        const ImVec2      size     = ImGui::CalcTextSize(text);
        ImGui::GetWindowDrawList()->AddRectFilled(top_left, ImVec2{top_left.x + size.x, top_left.y + size.y}, IM_COL32(255, 176, 0, 255));
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 255));
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
        ImGui::SameLine();
    }

    const float frame_ms          = (context.time != nullptr) ? context.time->get_frame_time_average_ms() : 0.0f;
    const int   running_async_ops = context.running_async_ops.load();
    const int   pending_async_ops = context.pending_async_ops.load();
    if ((running_async_ops > 0) && (pending_async_ops > 0)) {
        ImGui::Text("%.2f ms %d running operations, %d queued operations", frame_ms, running_async_ops, pending_async_ops);
    } else if (running_async_ops > 0) {
        ImGui::Text("%.2f ms %d running operations", frame_ms, running_async_ops);
    } else if (pending_async_ops > 0) {
        ImGui::Text("%.2f ms %d queued operations", frame_ms, pending_async_ops);
    } else {
        ImGui::Text("%.2f ms", frame_ms);
    }
    ImGui::SameLine();

    // The scenes that play (Scene_play_controls rebuilds the text when a play starts or ends).
    if (context.scene_play_controls != nullptr) {
        const std::string& play_text = context.scene_play_controls->get_status_text();
        if (!play_text.empty()) {
            erhe::imgui::recorded_text(play_text);
            ImGui::SameLine();
        }
    }

    // The refusal of the last action, until the next key or mouse press (Operation_stack::get_refusal_notice()).
    if (context.operation_stack != nullptr) {
        const std::string& notice = context.operation_stack->get_refusal_notice();
        if (!notice.empty()) {
            erhe::imgui::recorded_text(notice);
            ImGui::SameLine();
        }
    }

    // The value and limit of a component edit in progress (doc/editor/transform.md "Limit of a drag").
    if (context.transform_tool != nullptr) {
        const Component_edit_state* const edit_state = context.transform_tool->get_component_edit_state();
        if ((edit_state != nullptr) && !edit_state->status_text.empty()) {
            erhe::imgui::recorded_text(edit_state->status_text);
            ImGui::SameLine();
        }
    }

    // A running or waiting scene save (scene_save_service.hpp).
    if ((context.scene_save_service != nullptr) && context.scene_save_service->imgui_status()) {
        ImGui::SameLine();
    }

    // Geogram operation progress (Remesh / atlas / ...); false when idle.
    if (erhe::geometry::get_geogram_progress(m_geogram_progress)) {
        ImGui::Text("%s %u%%", m_geogram_progress.task_name.c_str(), m_geogram_progress.percent);
        ImGui::SameLine();
        ImGui::ProgressBar(static_cast<float>(m_geogram_progress.percent) / 100.0f, ImVec2{160.0f, 0.0f});
        ImGui::SameLine();
    }

    if (erhe::file::get_file_notice(m_file_notice)) {
        if (ImGui::SmallButton("Dismiss")) {
            erhe::file::dismiss_file_notice();
        }
        ImGui::SameLine();
        erhe::imgui::recorded_text(m_file_notice);
        ImGui::SetItemTooltip("%s", m_file_notice.c_str());
        ImGui::SameLine();
    }
}

}
