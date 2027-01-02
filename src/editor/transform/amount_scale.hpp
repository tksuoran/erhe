#pragma once

#include <glm/glm.hpp>

#include <vector>

namespace editor {

enum class Amount_scale_axis : unsigned int { horizontal = 0, vertical };

// amount: a length, with more room for small values; fraction: even steps, told in percent.
enum class Amount_scale_kind : unsigned int { amount = 0, fraction };

class Amount_scale_parameters
{
public:
    const char*       label    {""};
    Amount_scale_axis axis     {Amount_scale_axis::horizontal};
    Amount_scale_kind kind     {Amount_scale_kind::amount};
    glm::vec2         pointer  {0.0f};   // in the viewport; the scale has the value there
    float             value    {0.0f};
    float             end      {1.0f};   // the value at the end of the scale, above 0
    float             least    {0.0f};   // the scale is drawn from least to greatest; no value below a least of 0
    float             greatest {1.0f};
    float             length   {480.0f}; // pixels from 0 to end
    float             direction{1.0f};   // 1 or -1: how the pixel coordinate changes as the value grows
};

class Amount_tick
{
public:
    float value   {0.0f};
    bool  is_major{false}; // gets a label where there is room
};

// The direction and length of a scale that starts at a place of the viewport: toward the end when there is room there.
class Amount_scale_room
{
public:
    float direction{1.0f};
    float length   {0.0f};
};
[[nodiscard]] auto get_amount_scale_room(float place, float viewport_size) -> Amount_scale_room;       // from 0 one way
[[nodiscard]] auto get_signed_amount_scale_room(float place, float viewport_size) -> Amount_scale_room; // both ways

// The scale a modal edit draws in the viewport and reads its value from, along one axis (doc/editor/transform.md "Amount scale").
class Amount_scale
{
public:
    Amount_scale() = default;
    explicit Amount_scale(const Amount_scale_parameters& parameters);

    [[nodiscard]] auto is_active     () const -> bool { return m_is_active; }
    [[nodiscard]] auto get_parameters() const -> const Amount_scale_parameters& { return m_parameters; }
    [[nodiscard]] auto get_value     (glm::vec2 pointer) const -> float; // rounded to what a pixel can tell apart
    [[nodiscard]] auto get_place     (float value) const -> float;       // of the pixel coordinate of the axis
    void get_ticks(std::vector<Amount_tick>& out_ticks) const;           // clears; ascending from 0, then descending below it

private:
    [[nodiscard]] auto get_coordinate(glm::vec2 pointer) const -> float;
    [[nodiscard]] auto get_share     (float value) const -> float;       // of the length

    Amount_scale_parameters m_parameters;
    float                   m_zero     {0.0f};
    bool                    m_is_active{false};
};

} // namespace editor
