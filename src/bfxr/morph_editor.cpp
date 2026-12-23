#include "morph_editor.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Morph_editor::draw(Sound_tab&)
{
    erhe::imgui::recorded_text("Morph editor");
}

} // namespace bfxr
