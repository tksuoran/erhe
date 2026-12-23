#pragma once

#include "erhe_bfxr/parameter_value.hpp"

#include <imgui/imgui.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::bfxr {
    class Parameter_definition;
    class Synth;
    class Synth_definition;
}

namespace bfxr {

class Sound_tab;

// The place and the values of the graph in the units of the page, 320 x 42 with a font of 16 pixels in height
class Transition_graph
{
public:
    enum class Part { start, end, both };

    static constexpr double width  = 320.0;
    static constexpr double height = 42.0;
    static constexpr double left   = 8.0;
    static constexpr double right  = 312.0;
    static constexpr double top    = 6.0;
    static constexpr double bottom = 36.0;

    [[nodiscard]] static auto get_y    (double value) -> double;
    [[nodiscard]] static auto get_value(double y) -> double;
    [[nodiscard]] static auto get_end_x(std::string_view curve) -> double; // of the B handle: the peak of a curve that returns
    [[nodiscard]] static auto shift    (const erhe::bfxr::Transition& value, double amount) -> erhe::bfxr::Transition; // both ends, as far as both can go
    [[nodiscard]] static auto pick     (const erhe::bfxr::Transition& value, double x, double y) -> Part;
};

// The A and B handles, the curve and the readouts of one transition parameter (doc/bfxr.md "Transitions").
// One object draws all transitions of a panel: only one is used at a time.
class Transition_editor
{
public:
    // Right of the lock and the name
    void draw(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter);

    // Before the panels are drawn: a key can hide the graph or open another tab while the mouse holds a handle
    void finish_hidden_drag();

private:
    using Part = Transition_graph::Part;

    static constexpr std::size_t sample_count = 161;

    class Curve_shape
    {
    public:
        const erhe::bfxr::Synth_definition* definition{nullptr};
        std::string                         curve;
        std::array<float, sample_count>     values{}; // from 0 to 1 for A at 0 and B at 1
    };

    class Drag
    {
    public:
        Sound_tab*             tab       {nullptr};
        ImGuiID                id        {0}; // of the graph
        Part                   part      {Part::both};
        double                 y         {0.0};
        erhe::bfxr::Transition initial;
        bool                   is_changed{false};
    };

    void draw_readouts(const erhe::bfxr::Synth& synth, const erhe::bfxr::Parameter_definition& parameter, float width);
    void draw_graph   (Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, float width);
    void draw_curves  (Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, float width);
    void finish_drag  ();
    void move         (Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, double y);
    void press_keys   (Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, Part part, ImGuiID id);

    // Valid until the next call
    [[nodiscard]] auto get_shape(const erhe::bfxr::Synth& synth, std::string_view curve) -> const Curve_shape&;

    Drag                     m_drag;
    std::vector<Curve_shape> m_shapes; // of the curves that were drawn
};

} // namespace bfxr
