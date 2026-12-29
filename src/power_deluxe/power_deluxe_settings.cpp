#include "power_deluxe_settings.hpp"

#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace power_deluxe {

namespace {

// Makes each item that a finger presses at least get_touch_item_size() high and, with a text, wide (doc/power_deluxe.md "Touch style")
void apply_touch_style(ImGuiStyle& style, const float font_pixels)
{
    const float padding = std::max(dp(4.0f), std::ceil(0.5f * (get_touch_item_size() - std::floor(font_pixels))));
    const float gap     = dp(8.0f);
    style.FramePadding        = ImVec2{padding, padding};
    style.ItemSpacing         = ImVec2{gap, gap};
    style.ItemInnerSpacing    = ImVec2{gap, gap};
    style.CellPadding         = ImVec2{dp(4.0f), dp(4.0f)};
    style.WindowPadding       = ImVec2{gap, gap};
    style.SelectableTextAlign = ImVec2{0.0f, 0.5f};
    style.ScrollbarSize       = dp(8.0f); // it only shows the place: a finger scrolls by a drag of the content
    style.ScrollbarPadding    = dp(1.0f);
    style.GrabMinSize         = dp(32.0f);
    style.FrameRounding       = dp(8.0f);
    style.FrameBorderSize     = dp(1.0f);
    style.PopupRounding       = dp(8.0f);
    style.HoverDelayShort     = FLT_MAX; // a finger has no tooltips
    style.WindowRounding      = 0.0f;
    style.WindowBorderSize    = 0.0f;
    style.PopupBorderSize     = dp(1.0f);
}

// Those of the drafts
void apply_touch_colors(ImGuiStyle& style)
{
    const ImVec4 button  {0.196f, 0.243f, 0.314f, 1.0f};
    const ImVec4 selected{0.176f, 0.424f, 0.710f, 1.0f};
    const ImVec4 field   {0.145f, 0.180f, 0.231f, 1.0f};
    const ImVec4 window  {0.090f, 0.110f, 0.141f, 1.0f};
    style.Colors[ImGuiCol_Text]           = ImVec4{0.933f, 0.945f, 0.961f, 1.0f};
    style.Colors[ImGuiCol_TextDisabled]   = ImVec4{0.667f, 0.714f, 0.773f, 1.0f};
    style.Colors[ImGuiCol_WindowBg]       = window;
    style.Colors[ImGuiCol_ChildBg]        = ImVec4{0.0f, 0.0f, 0.0f, 0.0f};
    style.Colors[ImGuiCol_PopupBg]        = window;
    style.Colors[ImGuiCol_ModalWindowDimBg] = ImVec4{0.0f, 0.0f, 0.0f, 0.5f};
    style.Colors[ImGuiCol_TableHeaderBg]  = field;
    style.Colors[ImGuiCol_Border]         = ImVec4{0.333f, 0.392f, 0.478f, 1.0f};
    style.Colors[ImGuiCol_Button]         = button;
    style.Colors[ImGuiCol_ButtonHovered]  = button; // a finger does not hover
    style.Colors[ImGuiCol_ButtonActive]   = selected;
    style.Colors[ImGuiCol_FrameBg]        = field;
    style.Colors[ImGuiCol_FrameBgHovered] = field;
    style.Colors[ImGuiCol_FrameBgActive]  = button;
    style.Colors[ImGuiCol_CheckMark]      = style.Colors[ImGuiCol_Text];
    style.Colors[ImGuiCol_SliderGrab]     = selected;
    style.Colors[ImGuiCol_SliderGrabActive] = selected;
    style.Colors[ImGuiCol_Header]         = selected;
    style.Colors[ImGuiCol_HeaderHovered]  = button;
    style.Colors[ImGuiCol_HeaderActive]   = selected;
}

}

Power_deluxe_settings::Power_deluxe_settings()
{
    if (get_ui_mode() == Ui_mode::touch) {
        imgui.strong_font               = "res/fonts/SourceSansPro-Semibold.otf";
        imgui.material_design_font_size = imgui.font_size; // loads the icons of the buttons (touch_icons.hpp)
    }
}

void Power_deluxe_settings::apply_ui_font(erhe::imgui::Imgui_renderer& imgui_renderer, const erhe::imgui::Layout_scaling layout_scaling)
{
    imgui_renderer.on_font_config_changed(imgui, layout_scaling);
    set_ui_font_size(imgui.scale_factor * imgui.font_size);
    set_pixels_per_dp(imgui.scale_factor);
    if ((get_ui_mode() == Ui_mode::touch) && (style != nullptr)) {
        apply_touch_style(*style, imgui.scale_factor * imgui.font_size);
        apply_touch_colors(*style);
        set_strong_text_font(imgui_renderer.strong_font());
    }
}

}
