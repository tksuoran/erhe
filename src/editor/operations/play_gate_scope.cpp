#include "operations/play_gate_scope.hpp"
#include "operations/operation_stack.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <string>

namespace editor {

namespace {

enum class Group_content : unsigned int {
    empty = 0,
    items
};

// An empty group (a filter hid every control of the block) ends without an item, so it takes no space.
auto end_group() -> Group_content
{
    ImGuiGroupData&  group = ImGui::GetCurrentContext()->GroupStack.back();
    const ImVec2     start = group.BackupCursorPos;
    const ImVec2     end   = ImGui::GetCurrentWindow()->DC.CursorPos;
    const bool       empty = (start.x == end.x) && (start.y == end.y);
    group.EmitItem = !empty;
    ImGui::EndGroup();
    return empty ? Group_content::empty : Group_content::items;
}

} // anonymous namespace

Play_gate_scope::Play_gate_scope(const Operation_stack& operation_stack, const Play_hold hold, const std::string_view action, const Play_gate_extent extent)
    : m_operation_stack{operation_stack}
    , m_hold           {hold}
    , m_action         {action}
    , m_extent         {extent}
{
    if (m_hold != Play_hold::playing) {
        return;
    }
    if (m_extent == Play_gate_extent::group) {
        ImGui::BeginGroup();
    }
    ImGui::BeginDisabled();
}

Play_gate_scope::~Play_gate_scope() noexcept
{
    if (m_hold != Play_hold::playing) {
        return;
    }
    ImGui::EndDisabled();
    if ((m_extent == Play_gate_extent::group) && (end_group() == Group_content::empty)) {
        return;
    }
    play_gate_tooltip(m_operation_stack, m_hold, m_action);
}

auto gated_button(const char* const label, const Operation_stack& operation_stack, const Play_hold hold, const std::string_view action, const ImVec2& size) -> bool
{
    const Play_gate_scope play_gate{operation_stack, hold, action};
    return ImGui::Button(label, size);
}

auto gated_small_button(const char* const label, const Operation_stack& operation_stack, const Play_hold hold, const std::string_view action) -> bool
{
    const Play_gate_scope play_gate{operation_stack, hold, action};
    return ImGui::SmallButton(label);
}

void play_gate_tooltip(const Operation_stack& operation_stack, const Play_hold hold, const std::string_view action)
{
    if ((hold == Play_hold::playing) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        const std::string refusal = operation_stack.get_play_refusal(action); // built on hover only
        ImGui::BeginTooltip();
        erhe::imgui::recorded_text(refusal);
        ImGui::EndTooltip();
    }
}

} // namespace editor
