#pragma once

namespace bfxr {

class Sound_tab;

// The preset and template buttons, Randomize and Mutate among them (I12)
class Template_panel
{
public:
    void draw(Sound_tab& tab);
    // "Create new sound", which stays in view under the buttons as they scroll
    void draw_options(Sound_tab& tab);
};

} // namespace bfxr
