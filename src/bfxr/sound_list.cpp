#include "sound_list.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Sound_list::draw(Sound_tab&)
{
    erhe::imgui::recorded_text("Sounds");
}

} // namespace bfxr
