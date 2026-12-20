#include "hextiles_settings.hpp"

#include "ui_scale.hpp"

namespace hextiles {

void Hextiles_settings::apply_ui_font(erhe::imgui::Imgui_renderer& imgui_renderer)
{
    imgui_renderer.on_font_config_changed(imgui);
    set_ui_font_size(imgui.scale_factor * imgui.font_size);
}

}
