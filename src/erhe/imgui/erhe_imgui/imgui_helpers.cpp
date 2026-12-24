#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <cmath>

namespace erhe::imgui {

const ImVec4 c_color                  = ImVec4{0.30f, 0.40f, 0.80f, 1.0f};
const ImVec4 c_color_hovered          = ImVec4{0.40f, 0.50f, 0.90f, 1.0f};
const ImVec4 c_color_active           = ImVec4{0.50f, 0.60f, 1.00f, 1.0f}; // pressed
const ImVec4 c_color_disabled         = ImVec4{0.28f, 0.28f, 0.28f, 1.0f};
const ImVec4 c_color_disabled_hovered = ImVec4{0.28f, 0.28f, 0.28f, 1.0f};
const ImVec4 c_color_disabled_active  = ImVec4{0.28f, 0.28f, 0.28f, 1.0f}; // pressed

void make_text_with_background(const char* text, float rounding, const ImVec4 background_color)
{
    ImGui::PushStyleVar  (ImGuiStyleVar_FrameRounding, rounding);
    ImGui::PushStyleColor(ImGuiCol_Button,        background_color);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, background_color);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,  background_color);
    ImGui::Button        (text);
    ImGui::PopStyleColor (3);
    ImGui::PopStyleVar   ();
}

void begin_button_style(const Item_mode mode)
{
    if (mode == Item_mode::active) {
        ImGui::PushStyleColor(ImGuiCol_Button,        c_color);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, c_color_hovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  c_color_active);
    } else if (mode == Item_mode::disabled) {
        ImGui::PushStyleColor(ImGuiCol_Button,        c_color_disabled);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, c_color_disabled_hovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,  c_color_disabled_active);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{2.0f, 1.0f});
}

void end_button_style(const Item_mode mode)
{
    ImGui::PopStyleVar();
    if (mode != Item_mode::normal) {
        ImGui::PopStyleColor(3);
    }
}

auto make_button(const char* label, const Item_mode mode, const ImVec2 size) -> bool
{
    begin_button_style(mode);
    const bool pressed = ImGui::Button(label, size) && (mode != Item_mode::disabled);
    end_button_style(mode);
    return pressed;
}

auto make_small_button(const char* label, const Item_mode mode) -> bool
{
    begin_button_style(mode);
    const bool pressed = ImGui::SmallButton(label) && (mode != Item_mode::disabled);
    end_button_style(mode);
    return pressed;
}

void make_check_box(const char* label, bool* value, const Item_mode mode)
{
    const bool original_value = *value;
    if (mode == Item_mode::disabled) {
        ImGui::PushStyleColor(ImGuiCol_CheckMark, c_color_disabled);
    }
    ImGui::Checkbox(label, value);
    if (mode == Item_mode::disabled) {
        ImGui::PopStyleColor(1);
        *value = original_value;
    }
}

void Value_edit_state::combine(const Value_edit_state& other)
{
    value_changed = value_changed || other.value_changed;
    edit_ended    = edit_ended    || other.edit_ended;
    active        = active        || other.active;
}

auto make_scalar_button(
    float* const      value,
    const float       value_min,
    const float       value_max,
    const uint32_t    text_color,
    const uint32_t    background_color,
    const char* const label,
    const char* const imgui_label
) -> Value_edit_state
{
    ImGui::PushStyleColor  (ImGuiCol_Text,          text_color);
    ImGui::PushStyleColor  (ImGuiCol_Button,        background_color);
    ImGui::PushStyleColor  (ImGuiCol_ButtonHovered, background_color);
    ImGui::PushStyleColor  (ImGuiCol_ButtonActive,  background_color);
    if (label != nullptr) {
        ImGui::SetNextItemWidth(12.0f);
    }
    ImGui::PushItemFlag    (ImGuiItemFlags_NoNav, true);
    ImGui::Button          (label);
    ImGui::PopItemFlag     ();
    ImGui::SameLine        ();
    ImGui::PopStyleColor   (4);
    ImGui::SetNextItemWidth(100.0f);

    constexpr float value_speed = 0.02f;
    const auto value_changed = ImGui::DragFloat(
        imgui_label,
        value,
        value_speed,
        value_min,
        value_max,
        "%.3f",
        ImGuiSliderFlags_NoRoundToFormat
    );
    return Value_edit_state{
        .value_changed = value_changed,
        .edit_ended    = ImGui::IsItemDeactivatedAfterEdit(),
        .active        = ImGui::IsItemActive()
    };
};

auto make_scalar_button(
    float* const      value,
    const float       value_min,
    const float       value_max,
    const char* const imgui_label
) -> Value_edit_state
{
    constexpr float value_speed = 0.02f;
    const auto value_changed = ImGui::DragFloat(
        imgui_label,
        value,
        value_speed,
        value_min,
        value_max,
        "%.3f",
        ImGuiSliderFlags_NoRoundToFormat
    );
    return Value_edit_state{
        .value_changed = value_changed,
        .edit_ended    = ImGui::IsItemDeactivatedAfterEdit(),
        .active        = ImGui::IsItemActive()
    };
};

auto make_drag_vec3(
    glm::vec3&               value,
    std::optional<glm::vec3> value_min,
    std::optional<glm::vec3> value_max,
    const float              value_speed,
    const ImGuiSliderFlags   flags,
    const char*              imgui_label,
    const char*              format_string
) -> Value_edit_state
{
    const auto value_changed = ImGui::DragScalarN(
        imgui_label,
        ImGuiDataType_Float,
        &value.x,
        3,
        value_speed,
        value_min.has_value() ? &value_min.value().x : nullptr,
        value_max.has_value() ? &value_max.value().x : nullptr,
        format_string,
        flags
    );
    return Value_edit_state{
        .value_changed = value_changed,
        .edit_ended    = ImGui::IsItemDeactivatedAfterEdit(),
        .active        = ImGui::IsItemActive()
    };
}

auto make_drag_vec4(
    glm::vec4&               value,
    std::optional<glm::vec4> value_min,
    std::optional<glm::vec4> value_max,
    const float              value_speed,
    const ImGuiSliderFlags   flags,
    const char*              imgui_label,
    const char*              format_string
) -> Value_edit_state
{
    const auto value_changed = ImGui::DragScalarN(
        imgui_label,
        ImGuiDataType_Float,
        &value.x,
        4,
        value_speed,
        value_min.has_value() ? &value_min.value().x : nullptr,
        value_max.has_value() ? &value_max.value().x : nullptr,
        format_string,
        flags
    );
    return Value_edit_state{
        .value_changed = value_changed,
        .edit_ended    = ImGui::IsItemDeactivatedAfterEdit(),
        .active        = ImGui::IsItemActive()
    };
}

auto make_input_vec4(
    glm::vec4&   value,
    const char*  imgui_label,
    const char** format_strings
) -> Value_edit_state
{
    //const auto value_changed = ImGui::InputScalarN(
    //    imgui_label,
    //    ImGuiDataType_Float,
    //    &value.x,
    //    4,
    //    nullptr,
    //    nullptr,
    //    format_string,
    //    ImGuiInputTextFlags_None
    //);
    auto input_scalar_n = [](
        const char*         label,
        ImGuiDataType       data_type,
        void*               p_data,
        int                 components,
        const void*         p_step,
        const void*         p_step_fast,
        const char**        format,
        ImGuiInputTextFlags flags
    ) -> bool
    {
        using namespace ImGui;
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (window->SkipItems)
            return false;

        ImGuiContext& g = *GImGui;
        bool value_changed = false;
        ImGui::BeginGroup();
        ImGui::PushID(label);
        ImGui::PushMultiItemsWidths(components, CalcItemWidth());
        size_t type_size = sizeof(float); // GDataTypeInfo[data_type].Size;
        for (int i = 0; i < components; i++)
        {
            ImGui::PushID(i);
            if (i > 0)
                ImGui::SameLine(0, g.Style.ItemInnerSpacing.x);
            value_changed |= ImGui::InputScalar("", data_type, p_data, p_step, p_step_fast, format[i], flags);
            ImGui::PopID();
            ImGui::PopItemWidth();
            p_data = (void*)((char*)p_data + type_size);
        }
        ImGui::PopID();

        const char* label_end = ImGui::FindRenderedTextEnd(label);
        if (label != label_end)
        {
            ImGui::SameLine(0.0f, g.Style.ItemInnerSpacing.x);
            ImGui::TextEx(label, label_end);
        }

        ImGui::EndGroup();
        return value_changed;
    };
    const auto value_changed = input_scalar_n(
        imgui_label,
        ImGuiDataType_Float,
        &value.x,
        4,
        nullptr,
        nullptr,
        format_strings,
        ImGuiInputTextFlags_None
    );


    return Value_edit_state{
        .value_changed = value_changed,
        .edit_ended    = ImGui::IsItemDeactivatedAfterEdit(),
        .active        = ImGui::IsItemActive()
    };
}

auto make_angle_button(
    float&            radians_value,
    float             value_min,
    float             value_max,
    const uint32_t    text_color,
    const uint32_t    background_color,
    const char* const label,
    const char* const imgui_label
) -> Value_edit_state
{
    ImGui::PushStyleColor  (ImGuiCol_Text,          text_color);
    ImGui::PushStyleColor  (ImGuiCol_Button,        background_color);
    ImGui::PushStyleColor  (ImGuiCol_ButtonHovered, background_color);
    ImGui::PushStyleColor  (ImGuiCol_ButtonActive,  background_color);
    ImGui::SetNextItemWidth(12.0f);
    ImGui::PushItemFlag    (ImGuiItemFlags_NoNav, true);
    ImGui::Button          (label);
    ImGui::PopItemFlag     ();
    ImGui::SameLine        ();
    ImGui::PopStyleColor   (4);
    ImGui::SetNextItemWidth(100.0f);

    float degrees_value = glm::degrees<float>(radians_value);
    constexpr float value_speed = 1.0f;

    const bool value_changed = ImGui::DragFloat(
        imgui_label,
        &degrees_value,
        value_speed,
        glm::degrees<float>(value_min),
        glm::degrees<float>(value_max),
        "%.f\xc2\xb0",
        ImGuiSliderFlags_NoRoundToFormat
    );
    if (value_changed) {
        radians_value = glm::radians<float>(degrees_value);
    }
    return Value_edit_state{
        .value_changed = value_changed,
        .edit_ended    = ImGui::IsItemDeactivatedAfterEdit(),
        .active        = ImGui::IsItemActive()
    };
};

auto make_angle_button(
    float&            radians_value,
    float             value_min,
    float             value_max,
    const char* const imgui_label
) -> Value_edit_state
{
    float degrees_value = glm::degrees<float>(radians_value);
    constexpr float value_speed = 1.0f;

    const bool value_changed = ImGui::DragFloat(
        imgui_label,
        &degrees_value,
        value_speed,
        glm::degrees<float>(value_min),
        glm::degrees<float>(value_max),
        "%.f\xc2\xb0",
        ImGuiSliderFlags_NoRoundToFormat
    );
    if (value_changed) {
        radians_value = glm::radians<float>(degrees_value);
    }
    return Value_edit_state{
        .value_changed = value_changed,
        .edit_ended    = ImGui::IsItemDeactivatedAfterEdit(),
        .active        = ImGui::IsItemActive()
    };
}

// Mirrors ImGui::BeginPopupModal()'s handling of the title-bar close button.
// Passing 'open' to Begin() draws the close button, but clicking it only sets
// *open = false - the popup's open/closed state lives in ImGui's OpenPopupStack,
// so we must also call ClosePopupToLevel() to actually dismiss it. The caller is
// expected to set *open = true when it calls OpenPopup() (same contract as
// BeginPopupModal()): *open is true while the popup is open and is reset to false
// once it has been closed (by the close button, an outside click, or the caller).
auto begin_popup_with_title_and_open(ImGuiID id, const char* name, bool* open, ImGuiWindowFlags extra_window_flags) -> bool
{
    ImGuiContext* const g = ImGui::GetCurrentContext();
    ERHE_VERIFY(g != nullptr);
    if (!ImGui::IsPopupOpen(id, ImGuiPopupFlags_None)) {
        g->NextWindowData.ClearFlags();
        if ((open != nullptr) && *open) {
            *open = false;
        }
        return false;
    }

    const bool is_open = ImGui::Begin(name, open, extra_window_flags | ImGuiWindowFlags_Popup | ImGuiWindowFlags_NoDocking);
    if (!is_open || ((open != nullptr) && !*open)) {
        // NB: is_open can be false when the popup is completely clipped (e.g. zero size display).
        ImGui::EndPopup();
        if (is_open) {
            ImGui::ClosePopupToLevel(g->BeginPopupStack.Size, true);
        }
        return false;
    }
    return is_open;
}

auto any_item_edited_this_frame() -> bool
{
    // Set by ImGui::MarkItemEdited(), which every value widget calls on edit
    // (including Selectable, so combos count); plain Button presses do not.
    ImGuiContext* const g = ImGui::GetCurrentContext();
    ERHE_VERIFY(g != nullptr);
    return g->ActiveIdHasBeenEditedThisFrame;
}

auto is_input_owned_elsewhere(ImGuiWindow* const window) -> bool
{
    ImGuiContext* const g = ImGui::GetCurrentContext();
    ERHE_VERIFY(g != nullptr);
    ERHE_VERIFY(window != nullptr);

    // An active item keeps the mouse and the keyboard (a text field stays
    // active after its click) until it is deactivated. Popup and dock
    // hierarchies are not crossed: a popup or a dock node tab bar is not part
    // of the window that opened or hosts it.
    if (g->ActiveId != 0) {
        if ((g->ActiveIdWindow == nullptr) || !ImGui::IsWindowChildOf(g->ActiveIdWindow, window, false, false)) {
            return true;
        }
    }

    // A held button belongs to where it was pressed, also when the press
    // activated no item.
    const ImGuiIO& io = g->IO;
    const ImRect window_rect = window->Rect();
    for (int button = 0; button < ImGuiMouseButton_COUNT; ++button) {
        if (io.MouseDown[button] && !window_rect.Contains(io.MouseClickedPos[button])) {
            return true;
        }
    }
    return false;
}

auto begin_drag_drop_source(ImGuiDragDropFlags flags) -> bool
{
    ImGuiContext* const g = ImGui::GetCurrentContext();
    ERHE_VERIFY(g != nullptr);

    if ((g->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0) {
        return false;
    }

    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    // The pressed item is the source, not the hovered one: a fast drag leaves the item before ImGui reports a drag.
    return ImGui::BeginDragDropSource(flags);
}

auto combo_fit_width(const char* label, int* current_item, const char* const items[], int items_count) -> bool
{
    const char* const preview = ((*current_item >= 0) && (*current_item < items_count)) ? items[*current_item] : "";
    bool changed = false;
    if (ImGui::BeginCombo(label, preview, ImGuiComboFlags_WidthFitPreview | ImGuiComboFlags_HeightLargest)) {
        for (int i = 0; i < items_count; ++i) {
            const bool selected = (i == *current_item);
            if (ImGui::Selectable(items[i], selected) && (*current_item != i)) {
                *current_item = i;
                changed = true;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

auto make_line_width_edit(const char* label, float& width) -> bool
{
    static constexpr const char* c_unit_strings[] = {"px", "3D"};
    float size    = std::abs(width);
    int   unit    = (width > 0.0f) ? 1 : 0;
    bool  changed = false;
    ImGui::PushID(label);
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(60.0f);
    changed = ImGui::DragFloat("##size", &size, 0.1f, 0.1f, 100.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp) || changed;
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    changed = combo_fit_width("##unit", &unit, c_unit_strings, IM_ARRAYSIZE(c_unit_strings)) || changed;
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("px: the same width on the screen at every distance\n3D: a size in the scene, wider when close");
    }
    ImGui::EndGroup();
    ImGui::PopID();
    if (changed) {
        width = (unit == 1) ? size : -size;
    }
    return changed;
}

void draw_spinner(const ImVec2 center, const float radius, const float thickness, const ImU32 color)
{
    if (radius <= 0.0f) {
        return;
    }
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    if (draw_list == nullptr) {
        return;
    }
    // One turn per c_period_s, an arc covering c_arc_turns of the circle.
    constexpr float c_period_s   = 1.2f;
    constexpr float c_arc_turns  = 0.72f;
    constexpr int   c_segments   = 24;
    constexpr float c_two_pi     = 6.28318530718f;
    const float time_s     = static_cast<float>(ImGui::GetTime());
    const float turns      = time_s / c_period_s;
    const float start_angle = (turns - std::floor(turns)) * c_two_pi;
    draw_list->PathClear();
    draw_list->PathArcTo(center, radius, start_angle, start_angle + (c_arc_turns * c_two_pi), c_segments);
    draw_list->PathStroke(color, thickness, ImDrawFlags_None);
}

} // namespace erhe::imgui
