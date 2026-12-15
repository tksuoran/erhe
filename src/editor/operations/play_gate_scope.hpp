#pragma once

#include "operations/live_edit.hpp"

#include <imgui/imgui.h>

#include <string_view>

namespace editor {

class Operation_stack;

// How much a Play_gate_scope covers: one item (its tooltip is the last item's), or a block of items drawn as one group.
enum class Play_gate_extent : unsigned int {
    item = 0,
    group
};

// While a scene plays the controls drawn between its construction and destruction are disabled and carry the
// play refusal as their tooltip (doc/editor/operations.md "While a scene plays"). The window asks the stack once
// per frame (Operation_stack::get_play_hold()) and passes the answer; the tooltip text is built only when hovered.
class Play_gate_scope
{
public:
    Play_gate_scope(const Operation_stack& operation_stack, Play_hold hold, std::string_view action, Play_gate_extent extent = Play_gate_extent::item);
    ~Play_gate_scope() noexcept;
    Play_gate_scope(const Play_gate_scope&)            = delete;
    Play_gate_scope& operator=(const Play_gate_scope&) = delete;

    [[nodiscard]] auto is_playing() const -> bool { return m_hold == Play_hold::playing; }

private:
    const Operation_stack& m_operation_stack;
    Play_hold        m_hold;
    std::string_view m_action;
    Play_gate_extent m_extent;
};

// Buttons that edit: ImGui::Button() and ImGui::SmallButton() inside an item scope.
[[nodiscard]] auto gated_button(const char* label, const Operation_stack& operation_stack, Play_hold hold, std::string_view action, const ImVec2& size = ImVec2{0.0f, 0.0f}) -> bool;
[[nodiscard]] auto gated_small_button(const char* label, const Operation_stack& operation_stack, Play_hold hold, std::string_view action) -> bool;

// The refusal tooltip of the item just drawn disabled by a play (a menu entry, which cannot sit in a group).
void play_gate_tooltip(const Operation_stack& operation_stack, Play_hold hold, std::string_view action);

} // namespace editor
