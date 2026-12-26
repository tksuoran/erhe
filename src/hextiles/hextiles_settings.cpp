#include "hextiles_settings.hpp"

#include "ui_scale.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace hextiles {

namespace {

// Makes each item that a finger presses at least get_touch_item_size() high and, with a text, wide (doc/hextiles.md "Touch style")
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
    style.ScrollbarSize       = get_touch_item_size();
    style.GrabMinSize         = dp(32.0f);
}

}

void Hextiles_settings::apply_ui_font(erhe::imgui::Imgui_renderer& imgui_renderer)
{
    imgui_renderer.on_font_config_changed(imgui);
    set_ui_font_size(imgui.scale_factor * imgui.font_size);
    set_pixels_per_dp(imgui.scale_factor);
    if ((get_ui_mode() == Ui_mode::touch) && (style != nullptr)) {
        apply_touch_style(*style, imgui.scale_factor * imgui.font_size);
    }
}

}
