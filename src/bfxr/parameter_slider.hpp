#pragma once

#include <imgui/imgui.h>

#include <string_view>

namespace erhe::bfxr { class Parameter_definition; }

namespace bfxr {

class Sound_tab;

// The values that the slider of the page can give: steps from the minimum, two decimals, and eleven ticks that catch it
class Slider_scale
{
public:
    static constexpr int    tick_count    = 11;
    static constexpr double step          = 0.01;
    static constexpr double snap_distance = 0.005;

    explicit Slider_scale(const erhe::bfxr::Parameter_definition& parameter);

    [[nodiscard]] auto get_tick        (int index) const -> double;
    [[nodiscard]] auto get_default_tick() const -> int;                // the closest one, which is marked
    [[nodiscard]] auto get_fraction    (double value) const -> double; // 0 to 1
    [[nodiscard]] auto to_value        (double fraction) const -> double;
    [[nodiscard]] auto snap            (double value) const -> double;
    [[nodiscard]] auto step_from       (double value, int direction) const -> double;

    double min;
    double max;
    double default_value;
};

// The slider of one parameter (doc/bfxr.md "Parameters"). One object draws all sliders of a panel: only one is used at a time.
class Parameter_slider
{
public:
    // Disabled when the synth says so
    void draw(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, std::string_view tooltip, float width);

    void finish_hidden_drag(); // as in Transition_editor

private:
    void drag      (Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, const Slider_scale& scale, float track_min, float track_width, float tick_top);
    void finish_drag();
    void press_keys(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, const Slider_scale& scale, ImGuiID id);

    Sound_tab* m_dragged_tab  {nullptr};
    ImGuiID    m_dragged_id   {0};
    double     m_dragged_value{0.0}; // NaN before the first
    double     m_typed_value  {0.0}; // after a click with Ctrl
};

} // namespace bfxr
