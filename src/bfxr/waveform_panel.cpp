#include "waveform_panel.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Waveform_panel::draw(Sound_tab&)
{
    erhe::imgui::recorded_text("Waveform");
}

} // namespace bfxr
