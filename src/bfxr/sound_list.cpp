#include "sound_list.hpp"
#include "sound_tab.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace bfxr {

namespace {

// The texts of the page, but for the first two tooltips, which are garbled there
constexpr std::array<const char*, 4> c_button_labels{"Apply Sfx", "Revert Sfx", "Duplicate Sfx", "Clear All"};
constexpr std::array<const char*, 4> c_button_tooltips{
    "Keep the changes: Revert Sfx comes back to the sound as it is now.",
    "Undo the changes since the last Apply Sfx.",
    "Duplicate the currently-selected sound in the file list.",
    "Reset everything! Clean slate!"
};
constexpr const char* c_clear_all_popup = "Clear All##confirm";
constexpr const char* c_clear_all_text  = "Are you sure you want to clear all data in this synth (THIS DELETES ALL SOUNDS FROM THIS TAB)?";

[[nodiscard]] auto get_button_width(const char* const label) -> float
{
    return ImGui::CalcTextSize(label).x + (2.0f * ImGui::GetStyle().FramePadding.x);
}

// The buttons share a line as far as they fit
[[nodiscard]] auto is_on_line_of_previous(float& line_width, const float width, const float available_width) -> bool
{
    const float extended_width = line_width + ImGui::GetStyle().ItemSpacing.x + width;
    const bool  is_on_line     = (line_width > 0.0f) && (extended_width <= available_width);
    line_width = is_on_line ? extended_width : width;
    return is_on_line;
}

[[nodiscard]] auto get_buttons_height(const float available_width) -> float
{
    float line_width = 0.0f;
    int   line_count = 0;
    for (const char* const label : c_button_labels) {
        if (!is_on_line_of_previous(line_width, get_button_width(label), available_width)) {
            ++line_count;
        }
    }
    return static_cast<float>(line_count) * ImGui::GetFrameHeightWithSpacing();
}

// A square button with a cross
[[nodiscard]] auto draw_delete_button(const float size) -> bool
{
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const bool   clicked  = ImGui::Button("##delete", ImVec2{size, size});
    erhe::imgui::set_item_debug_label("Delete");
    ImGui::SetItemTooltip("%s", "Delete file");

    const float  inset     = std::round(0.32f * size);
    const float  thickness = std::max(1.0f, std::round(0.1f * ImGui::GetFontSize()));
    const ImU32  color     = ImGui::GetColorU32(ImGuiCol_Text);
    const ImVec2 a         {position.x + inset,        position.y + inset};
    const ImVec2 b         {position.x + size - inset, position.y + size - inset};
    ImDrawList&  draw_list = *ImGui::GetWindowDrawList();
    draw_list.AddLine(a, b, color, thickness);
    draw_list.AddLine(ImVec2{b.x, a.y}, ImVec2{a.x, b.y}, color, thickness);
    return clicked;
}

} // anonymous namespace

void Sound_list::draw(Sound_tab& tab)
{
    // A rename ends without a change when its tab, its sound or its editor is gone
    const bool is_rename_lost =
        (m_rename_tab != &tab) ||
        (m_rename_index != tab.get_selected_index()) ||
        ((m_rename_frame + 1) < ImGui::GetFrameCount());
    if (is_rename_lost) {
        m_rename_index = -1;
    }
    if (tab.take_scroll_to_selected()) {
        m_is_scroll_wanted = true;
    }

    const float row_height     = ImGui::GetFrameHeight();
    const float buttons_height = get_buttons_height(ImGui::GetContentRegionAvail().x);
    const float min_height     = (2.0f * row_height) + ImGui::GetStyle().ItemSpacing.y;
    const float list_height    = std::max(min_height, ImGui::GetContentRegionAvail().y - buttons_height);
    if (ImGui::BeginChild("##list", ImVec2{0.0f, list_height})) {
        draw_rows(tab, row_height);
    }
    ImGui::EndChild();

    draw_buttons(tab);
    draw_clear_all_confirmation(tab);
}

void Sound_list::draw_rows(Sound_tab& tab, const float row_height)
{
    const int   count          = static_cast<int>(tab.get_sounds().size());
    const float spacing        = ImGui::GetStyle().ItemSpacing.x;
    bool        is_row_removed = false;
    int         drawn_count    = 0;
    while ((drawn_count < count) && !is_row_removed) {
        const int index = drawn_count++;
        ImGui::PushID(index); // loaded names can repeat
        const float name_width = std::max(ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x - row_height - spacing);
        if (index == m_rename_index) {
            draw_name_editor(tab, name_width);
        } else {
            draw_name(tab, index, name_width);
        }
        if (m_is_scroll_wanted && (index == tab.get_selected_index())) {
            ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
            m_is_scroll_wanted = false;
        }
        ImGui::SameLine();
        if (draw_delete_button(row_height)) {
            tab.remove(index); // ends the loop
            is_row_removed = true;
        }
        ImGui::PopID();
    }
    // The height stays for this frame, so the scroll position stays
    if (drawn_count < count) {
        const float height = (static_cast<float>(count - drawn_count) * (row_height + ImGui::GetStyle().ItemSpacing.y)) - ImGui::GetStyle().ItemSpacing.y;
        ImGui::Dummy(ImVec2{0.0f, height});
    }
}

// The name is drawn over an item without a label, so "##" and "%" in it are shown
void Sound_list::draw_name(Sound_tab& tab, const int index, const float width)
{
    const Sound_entry& entry       = tab.get_sounds()[static_cast<std::size_t>(index)];
    const bool         is_selected = (index == tab.get_selected_index());
    const float        height      = ImGui::GetFrameHeight();
    const ImVec2       position    = ImGui::GetCursorScreenPos();
    const bool         clicked     = ImGui::Selectable("##name", is_selected, ImGuiSelectableFlags_None, ImVec2{width, height});
    if (erhe::imgui::is_item_recording()) {
        m_item_label = entry.file.name;
        if (entry.is_modified) {
            m_item_label += '*';
        }
        erhe::imgui::set_item_debug_label(m_item_label);
    }

    const std::string& name       = entry.file.name;
    const ImVec2       padding    = ImGui::GetStyle().FramePadding;
    const float        mark_width = entry.is_modified ? ImGui::CalcTextSize("*").x : 0.0f;
    const ImVec2       text_min   {position.x + padding.x, position.y + padding.y};
    const float        max_x      = position.x + width - mark_width;
    const ImVec2       text_size  = ImGui::CalcTextSize(name.data(), name.data() + name.size(), false);
    ImDrawList&        draw_list  = *ImGui::GetWindowDrawList();
    ImGui::RenderTextEllipsis(&draw_list, text_min, ImVec2{max_x, position.y + height}, max_x, name.data(), name.data() + name.size(), &text_size);
    if (entry.is_modified) {
        draw_list.AddText(ImVec2{std::min(text_min.x + text_size.x, max_x), text_min.y}, ImGui::GetColorU32(ImGuiCol_Text), "*");
    }

    // As on the page, the name of the selected sound can be edited
    if (clicked) {
        if (is_selected) {
            start_rename(tab);
        } else {
            tab.select(index);
        }
    }
}

// Enter and a click elsewhere give the name; Escape keeps the old one
void Sound_list::draw_name_editor(Sound_tab& tab, const float width)
{
    if (m_is_focus_wanted) {
        ImGui::SetKeyboardFocusHere();
        m_is_focus_wanted = false;
    }
    ImGui::SetNextItemWidth(width);
    ImGui::InputText("##rename", &m_rename_text);
    erhe::imgui::set_item_debug_label("Name");
    m_rename_frame = ImGui::GetFrameCount();
    if (ImGui::IsItemDeactivatedAfterEdit() && (tab.get_sounds()[static_cast<std::size_t>(m_rename_index)].file.name == m_rename_original)) {
        static_cast<void>(tab.rename(m_rename_index, m_rename_text));
    }
    if (ImGui::IsItemDeactivated()) {
        m_rename_index = -1;
    }
}

void Sound_list::start_rename(const Sound_tab& tab)
{
    m_rename_tab      = &tab;
    m_rename_index    = tab.get_selected_index();
    m_rename_frame    = ImGui::GetFrameCount();
    m_is_focus_wanted = true;
    m_rename_original = tab.get_selected_sound()->file.name;
    m_rename_text     = m_rename_original;
}

void Sound_list::draw_buttons(Sound_tab& tab)
{
    const Sound_entry* const selected    = tab.get_selected_sound();
    const bool               is_modified = (selected != nullptr) && selected->is_modified;
    const float              width       = ImGui::GetContentRegionAvail().x;
    float                    line_width  = 0.0f;
    int                      clicked     = -1;
    for (int i = 0; i < static_cast<int>(c_button_labels.size()); ++i) {
        if (is_on_line_of_previous(line_width, get_button_width(c_button_labels[i]), width)) {
            ImGui::SameLine();
        }
        ImGui::BeginDisabled((i < 2) && !is_modified); // Apply and Revert
        if (ImGui::Button(c_button_labels[i])) {
            clicked = i;
        }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", c_button_tooltips[i]);
    }
    switch (clicked) {
        case 0:  tab.apply();                         break;
        case 1:  tab.revert();                        break;
        case 2:  tab.duplicate();                     break;
        case 3:  ImGui::OpenPopup(c_clear_all_popup); break;
        default:                                     break;
    }
}

void Sound_list::draw_clear_all_confirmation(Sound_tab& tab)
{
    const ImGuiViewport& viewport = *ImGui::GetMainViewport();
    const float          em       = ImGui::GetFontSize();
    ImGui::SetNextWindowPos (viewport.GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    ImGui::SetNextWindowSize(ImVec2{std::min(24.0f * em, viewport.WorkSize.x - (2.0f * em)), 0.0f});
    if (!ImGui::BeginPopupModal(c_clear_all_popup, nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        return;
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(c_clear_all_text);
    ImGui::PopTextWrapPos();
    // Without the keyboard cursor, which a mouse click hides, ImGui gives Enter to no item
    const bool is_confirmed = !ImGui::GetIO().NavVisible && (
        ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)
    );
    if (ImGui::Button("OK") || is_confirmed) {
        tab.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace bfxr
