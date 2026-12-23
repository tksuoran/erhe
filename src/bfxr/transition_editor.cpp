#include "transition_editor.hpp"

#include "erhe_bfxr/definitions.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Transition_editor::draw(Sound_tab&, const erhe::bfxr::Parameter_definition& parameter)
{
    erhe::imgui::recorded_text(parameter.display_name);
}

} // namespace bfxr
