#pragma once

namespace erhe::bfxr { class Parameter_definition; }

namespace bfxr {

class Sound_tab;

// The A and B handles and the curve of one transition parameter (I28); Parameter_panel draws it in the row of the parameter, right of the lock and the name
class Transition_editor
{
public:
    void draw(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter);
};

} // namespace bfxr
