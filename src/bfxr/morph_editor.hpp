#pragma once

#include "transition_editor.hpp"

namespace erhe::bfxr {
    class Parameter_definition;
    class Synth;
}

namespace bfxr {

class Sound_tab;

// "Morph to" and its curve, for Transfxr (doc/bfxr.md "Transitions")
class Morph_editor
{
public:
    // Whether this editor draws the parameter, in place of Parameter_panel
    [[nodiscard]] static auto has_curve(const erhe::bfxr::Synth& synth, const erhe::bfxr::Parameter_definition& parameter) -> bool;

    void draw(Sound_tab& tab);
    void finish_hidden_drag(); // as in Transition_editor

private:
    void draw_target(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter);

    Transition_editor m_transition_editor;
};

} // namespace bfxr
