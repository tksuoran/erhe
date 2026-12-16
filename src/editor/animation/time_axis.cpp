#include "animation/time_axis.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace editor {

auto get_nice_step(const float raw_step) -> float
{
    if (!(raw_step > 0.0f) || !std::isfinite(raw_step)) {
        return 1.0f;
    }
    const float power    = std::pow(10.0f, std::floor(std::log10(raw_step)));
    const float mantissa = raw_step / power;
    if (mantissa < 1.5f) return 1.0f * power;
    if (mantissa < 3.5f) return 2.0f * power;
    if (mantissa < 7.5f) return 5.0f * power;
    return 10.0f * power;
}

auto get_grid_step(const float minimum, const float maximum, const float pixels, const float spacing) -> float
{
    const float raw_step = (maximum - minimum) * (spacing / std::max(pixels, 1.0f));
    // Even after rounding to a nice step, adding it must advance a float at either end.
    const float resolution = std::max(std::abs(minimum), std::abs(maximum)) * std::numeric_limits<float>::epsilon();
    return get_nice_step(std::max({raw_step, resolution, std::numeric_limits<float>::min()}));
}

void Time_axis::set_screen_x(const float x_min, const float width)
{
    m_screen_x = x_min;
    m_width    = width;
}

void Time_axis::set_range(const float time_min, const float time_max)
{
    m_time_min = time_min;
    m_time_max = time_max;
}

auto Time_axis::get_time_min() const -> float
{
    return m_time_min;
}

auto Time_axis::get_time_max() const -> float
{
    return m_time_max;
}

auto Time_axis::get_time_per_pixel() const -> float
{
    return (m_time_max - m_time_min) / std::max(m_width, 1.0f);
}

auto Time_axis::time_to_x(const float time) const -> float
{
    const float span = std::max(m_time_max - m_time_min, 1.0e-6f);
    return m_screen_x + ((time - m_time_min) / span) * m_width;
}

auto Time_axis::x_to_time(const float x) const -> float
{
    const float width = std::max(m_width, 1.0f);
    return m_time_min + ((x - m_screen_x) / width) * (m_time_max - m_time_min);
}

void Time_axis::pan_pixels(const float delta_x)
{
    const float shift = delta_x * get_time_per_pixel();
    m_time_min -= shift;
    m_time_max -= shift;
}

void Time_axis::zoom_around_x(const float x, const float factor)
{
    // A range below what a float tells apart at its times has no ticks.
    const float min_span = std::max({std::abs(m_time_min), std::abs(m_time_max), 1.0f}) * 1.0e-4f;
    const float span     = (m_time_max - m_time_min) * factor;
    if (((factor < 1.0f) && (span < min_span)) || ((factor > 1.0f) && (span > 1.0e6f))) {
        return;
    }
    const float pivot = x_to_time(x);
    m_time_min = pivot + (m_time_min - pivot) * factor;
    m_time_max = pivot + (m_time_max - pivot) * factor;
}

void Time_axis::frame_range(const float time_min, const float time_max)
{
    if (!(time_max >= time_min)) {
        m_time_min = 0.0f;
        m_time_max = 1.0f;
        return;
    }
    float margin = (time_max - time_min) * 0.05f;
    if (margin <= 0.0f) {
        margin = 0.5f;
    }
    m_time_min = time_min - margin;
    m_time_max = time_max + margin;
}

auto Time_axis::get_tick_step() const -> float
{
    return get_grid_step(m_time_min, m_time_max, m_width, 80.0f);
}

auto Time_axis::scrub(const Button_state button, const float x) -> std::optional<float>
{
    m_is_scrubbing = (button == Button_state::down);
    if (!m_is_scrubbing) {
        return std::nullopt;
    }
    return x_to_time(x);
}

auto Time_axis::is_scrubbing() const -> bool
{
    return m_is_scrubbing;
}

} // namespace editor
