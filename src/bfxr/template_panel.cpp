#include "template_panel.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Template_panel::draw(Sound_tab&)
{
    erhe::imgui::recorded_text("Templates");
}

void Template_panel::draw_options(Sound_tab&)
{
    erhe::imgui::recorded_text("Template options");
}

} // namespace bfxr
