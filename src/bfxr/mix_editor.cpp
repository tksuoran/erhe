#include "mix_editor.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Mix_editor::draw(Sound_tab&)
{
    erhe::imgui::recorded_text("Mix editor");
}

} // namespace bfxr
