#pragma once

#include <cstdint>
#include <optional>

struct ImDrawList;

namespace editor {

enum class Button_state : unsigned int {
    up = 0,
    down
};

// Rounds a raw step to 1, 2 or 5 times a power of ten (ticks of a ruler or a grid).
[[nodiscard]] auto get_nice_step(float raw_step) -> float;
[[nodiscard]] auto get_grid_step(float minimum, float maximum, float pixels, float spacing) -> float;

// The visible time range of a window and its mapping to the horizontal pixels of the
// window's canvas (doc/editor/editor.md "Animation window and playback"). It knows no
// animation: the owner tells it the range, the pixels and the keys and mouse.
class Time_axis
{
public:
    // The canvas: the screen x of its left edge and its width.
    void set_screen_x(float x_min, float width);
    // The visible range, which is the whole range of a window that does not pan and zoom.
    void set_range(float time_min, float time_max);

    [[nodiscard]] auto get_time_min() const -> float;
    [[nodiscard]] auto get_time_max() const -> float;
    [[nodiscard]] auto get_time_per_pixel() const -> float;
    [[nodiscard]] auto time_to_x(float time) const -> float;
    [[nodiscard]] auto x_to_time(float x) const -> float;

    // Moves the range with the pointer: the time under it stays under it.
    void pan_pixels(float delta_x);
    // Scales the range around the time under x; a factor below one zooms in. Stops where the ticks would fall together.
    void zoom_around_x(float x, float factor);
    // Shows the range with a margin; an empty or single-time range gets a margin of half a second,
    // and a range that is not one (the minimum above the maximum) shows 0 to 1.
    void frame_range(float time_min, float time_max);

    // The distance between ruler ticks: 1, 2 or 5 times a power of ten, about 80 pixels apart.
    [[nodiscard]] auto get_tick_step() const -> float;

    // The ticks as vertical lines from y_top to y_bottom and their time labels at label_y.
    void draw_ticks(ImDrawList& draw_list, float y_top, float y_bottom, float label_y, uint32_t grid_color, uint32_t label_color) const;
    // A line with a flag and the time at the top, on the side that has room for it; nothing outside the range.
    void draw_playhead_marker(ImDrawList& draw_list, float time, float y_top, float y_bottom, uint32_t color) const;

    // The time under x while the button is down, which is the scrub; nothing once it is up.
    [[nodiscard]] auto scrub(Button_state button, float x) -> std::optional<float>;
    [[nodiscard]] auto is_scrubbing() const -> bool;

private:
    float m_time_min   {0.0f};
    float m_time_max   {1.0f};
    float m_screen_x   {0.0f};
    float m_width      {1.0f};
    bool  m_is_scrubbing{false};
};

} // namespace editor
