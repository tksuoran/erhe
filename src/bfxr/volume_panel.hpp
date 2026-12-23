#pragma once

#include "parameter_slider.hpp"

namespace bfxr {

class Sound_tab;

// "Play on change" and the volume of the sound, which has no lock (I15, I16)
class Volume_panel
{
public:
    void draw(Sound_tab& tab);
    void finish_hidden_drag(); // as in Transition_editor

private:
    Parameter_slider m_slider;
};

} // namespace bfxr
