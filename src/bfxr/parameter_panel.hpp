#pragma once

#include "parameter_slider.hpp"
#include "transition_editor.hpp"

namespace erhe::bfxr {
    class Parameter_definition;
    class Synth;
    class Synth_definition;
}

namespace bfxr {

class Sound_tab;

// The parameters of the tab with their locks (doc/bfxr.md "Parameters")
class Parameter_panel
{
public:
    [[nodiscard]] static auto has_header(const erhe::bfxr::Synth_definition& definition) -> bool;

    void draw_header(Sound_tab& tab); // those with the header flag, which stay in view over the others
    void draw       (Sound_tab& tab);
    void finish_hidden_drag(); // as in Transition_editor

private:
    enum class Place { header, body };

    [[nodiscard]] static auto is_in   (const erhe::bfxr::Synth_definition& definition, const erhe::bfxr::Parameter_definition& parameter, Place place) -> bool;
    [[nodiscard]] static auto is_drawn(const erhe::bfxr::Synth& synth, const erhe::bfxr::Parameter_definition& parameter, Place place) -> bool;

    void draw_rows   (Sound_tab& tab, Place place);
    void draw_control(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter);
    void draw_choices(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter);
    void draw_hint   ();

    Parameter_slider  m_slider;
    Transition_editor m_transition_editor;
};

} // namespace bfxr
