#pragma once

namespace bfxr {

class Sound_tab;

// "Play on change" and the volume of the sound (I15, I16)
class Volume_panel
{
public:
    void draw(Sound_tab& tab);
};

} // namespace bfxr
