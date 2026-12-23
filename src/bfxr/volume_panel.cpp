#include "volume_panel.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Volume_panel::draw(Sound_tab&)
{
    erhe::imgui::recorded_text("Volume");
}

} // namespace bfxr
