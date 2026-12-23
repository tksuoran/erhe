#include "parameter_panel.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Parameter_panel::draw_header(Sound_tab&)
{
    erhe::imgui::recorded_text("Header parameters");
}

void Parameter_panel::draw(Sound_tab&)
{
    erhe::imgui::recorded_text("Parameters");
}

} // namespace bfxr
