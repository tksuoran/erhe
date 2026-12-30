#pragma once

#include "coordinate.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace power_deluxe {

// Distances are in display dp, relative to finger down.
class Touch_drag
{
public:
    void update(const glm::vec2 way)
    {
        const float distance = glm::length(way);
        // Keep cancellation latched even if the finger passes through the origin.
        if ((m_peak >= 24.0f) && ((distance < 12.0f) || ((m_peak - distance) >= 24.0f) || (glm::dot(m_previous, way) < 0.0f))) {
            m_canceled = true;
        }
        m_previous = way;
        m_peak = std::max(m_peak, distance);
        if (m_canceled || (distance < 24.0f)) {
            direction.reset();
            return;
        }
        const float angle = std::atan2(way.x, -way.y);
        const int sector = static_cast<int>(std::round(angle * (3.0f / std::numbers::pi_v<float>)));
        direction = static_cast<direction_t>((sector + 6) % 6);
        const float dominant = (std::abs(way.x) > std::abs(way.y)) ? way.x : way.y;
        product_step = (dominant > 0.0f) ? 1 : -1;
    }

    std::optional<direction_t> direction;
    int product_step{0};

private:
    glm::vec2 m_previous{0.0f};
    float     m_peak{0.0f};
    bool      m_canceled{false};
};

} // namespace power_deluxe
