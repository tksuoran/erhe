#pragma once

#include "transition_editor.hpp"

namespace bfxr {

class Sound_tab;

// The parameters of the tab with their locks (I13, I14)
class Parameter_panel
{
public:
    void draw_header(Sound_tab& tab); // those of header_properties, which stay in view over the others
    void draw       (Sound_tab& tab);

private:
    Transition_editor m_transition_editor;
};

} // namespace bfxr
