#pragma once

#include <string_view>

namespace bfxr {

class Sound_tab;

// The two sounds of Mixr (doc/bfxr.md "Mixr's mix editor")
class Mix_editor
{
public:
    void draw(Sound_tab& tab);

private:
    enum class Action { none, choose, regenerate, regenerate_both };

    // What a click of this frame asks for; an edit changes the sources that are being drawn
    class Request
    {
    public:
        Action           action{Action::none};
        int              slot  {0};
        std::string_view synth_name{}; // of choose; empty for no synth
    };

    void draw_slot(Sound_tab& tab, int slot, Request& request, bool& can_regenerate);
};

} // namespace bfxr
