#pragma once

namespace bfxr {

class Sound_tab;

// The last finished render, with its progress (I18)
class Waveform_panel
{
public:
    void draw(Sound_tab& tab);
};

} // namespace bfxr
