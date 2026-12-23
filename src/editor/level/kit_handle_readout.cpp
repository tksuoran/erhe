#include "level/kit_handle_readout.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

void Kit_readout_obstacles::add_line(const glm::vec2& a, const glm::vec2& b)
{
    ERHE_VERIFY(m_count < capacity);
    m_lines[m_count] = Kit_readout_line{.a = a, .b = b};
    ++m_count;
}

auto Kit_readout_obstacles::get_lines() const -> std::span<const Kit_readout_line>
{
    return std::span<const Kit_readout_line>{m_lines.data(), m_count};
}

auto is_on_line(const Kit_readout_box& box, const Kit_readout_line& line) -> bool
{
    // The part of the line, 0 at a and 1 at b, that is between the box's sides of each axis.
    const glm::vec2 d{line.b - line.a};
    float enter = 0.0f;
    float leave = 1.0f;
    for (int axis = 0; axis < 2; ++axis) {
        if (d[axis] == 0.0f) {
            if ((line.a[axis] < box.lo[axis]) || (line.a[axis] > box.hi[axis])) {
                return false;
            }
            continue;
        }
        const float t0 = (box.lo[axis] - line.a[axis]) / d[axis];
        const float t1 = (box.hi[axis] - line.a[axis]) / d[axis];
        enter = std::max(enter, std::min(t0, t1));
        leave = std::min(leave, std::max(t0, t1));
    }
    return enter <= leave;
}

auto get_clear_shift(const Kit_readout_place& place, const std::span<const Kit_readout_line> obstacles) -> glm::vec2
{
    const auto is_clear = [&place, obstacles](const glm::vec2& shift) -> bool {
        const Kit_readout_box box{.lo = place.box.lo + shift, .hi = place.box.hi + shift};
        return std::none_of(obstacles.begin(), obstacles.end(), [&box](const Kit_readout_line& line) { return is_on_line(box, line); });
    };
    const auto is_inside = [&place](const glm::vec2& shift) -> bool {
        return
            ((place.box.lo.x + shift.x) >= place.bounds.lo.x) && ((place.box.lo.y + shift.y) >= place.bounds.lo.y) &&
            ((place.box.hi.x + shift.x) <= place.bounds.hi.x) && ((place.box.hi.y + shift.y) <= place.bounds.hi.y);
    };
    if (is_clear(glm::vec2{0.0f})) {
        return glm::vec2{0.0f};
    }
    constexpr int step_count = 40;
    for (const float x : {0.0f, place.left_shift}) {
        for (int i = 0; i <= step_count; ++i) {
            for (const float direction : {1.0f, -1.0f}) {
                const glm::vec2 shift{x, direction * static_cast<float>(i) * place.step};
                if (is_inside(shift) && is_clear(shift)) {
                    return shift;
                }
            }
        }
    }
    return glm::vec2{0.0f};
}

} // namespace editor
