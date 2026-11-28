#pragma once

#include <glm/glm.hpp>

namespace erhe::terrain {

// Floor division: the region or tile of a negative coordinate is negative.
[[nodiscard]] constexpr auto floor_div(const int value, const int divisor) -> int
{
    const int quotient = value / divisor;
    return (((value % divisor) != 0) && ((value < 0) != (divisor < 0))) ? (quotient - 1) : quotient;
}

// A rectangle of integer grid coordinates: min inclusive, max exclusive.
class Sample_rectangle
{
public:
    [[nodiscard]] static auto from_inclusive(const glm::ivec2 first, const glm::ivec2 last) -> Sample_rectangle
    {
        return Sample_rectangle{.min = first, .max = last + glm::ivec2{1, 1}};
    }

    [[nodiscard]] auto is_empty() const -> bool
    {
        return (max.x <= min.x) || (max.y <= min.y);
    }
    [[nodiscard]] auto width() const -> int
    {
        return is_empty() ? 0 : (max.x - min.x);
    }
    [[nodiscard]] auto height() const -> int
    {
        return is_empty() ? 0 : (max.y - min.y);
    }
    [[nodiscard]] auto contains(const glm::ivec2 sample) const -> bool
    {
        return (sample.x >= min.x) && (sample.x < max.x) && (sample.y >= min.y) && (sample.y < max.y);
    }
    void include(const glm::ivec2 sample)
    {
        if (is_empty()) {
            min = sample;
            max = sample + glm::ivec2{1, 1};
            return;
        }
        min = glm::min(min, sample);
        max = glm::max(max, sample + glm::ivec2{1, 1});
    }
    void include(const Sample_rectangle& other)
    {
        if (other.is_empty()) {
            return;
        }
        if (is_empty()) {
            *this = other;
            return;
        }
        min = glm::min(min, other.min);
        max = glm::max(max, other.max);
    }
    [[nodiscard]] auto intersect(const Sample_rectangle& other) const -> Sample_rectangle
    {
        return Sample_rectangle{.min = glm::max(min, other.min), .max = glm::min(max, other.max)};
    }
    [[nodiscard]] auto expand(const int amount) const -> Sample_rectangle
    {
        return Sample_rectangle{.min = min - glm::ivec2{amount, amount}, .max = max + glm::ivec2{amount, amount}};
    }

    auto operator==(const Sample_rectangle& other) const -> bool = default;

    glm::ivec2 min{0, 0};
    glm::ivec2 max{0, 0};
};

}
