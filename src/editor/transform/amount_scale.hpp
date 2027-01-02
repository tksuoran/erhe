#pragma once

#include <vector>

namespace editor {

// amount: a length, with more room for small values; fraction: even steps, told in percent.
enum class Amount_scale_kind : unsigned int { amount = 0, fraction };

class Amount_scale_parameters
{
public:
    const char*       label    {""};
    Amount_scale_kind kind     {Amount_scale_kind::amount};
    float             end      {1.0f};   // a value, above 0, that the steps are a share of
    float             least    {0.0f};   // the scale goes from least to greatest
    float             greatest {1.0f};
    float             length   {480.0f}; // in pixels
    float             direction{1.0f};   // 1: the greatest value is at the right end, -1: at the left one
};

class Amount_tick
{
public:
    float value   {0.0f};
    bool  is_major{false}; // gets a label where there is room
};

// The slider of a modal edit (doc/editor/transform.md "Amount scale"). Places are pixels from its left end.
class Amount_scale
{
public:
    Amount_scale() = default;
    explicit Amount_scale(const Amount_scale_parameters& parameters);

    [[nodiscard]] auto get_parameters() const -> const Amount_scale_parameters& { return m_parameters; }
    [[nodiscard]] auto get_value     (float place) const -> float; // rounded to what a pixel can tell apart; an end outside of the scale
    [[nodiscard]] auto get_place     (float value) const -> float; // an end for a value outside of the scale
    void get_ticks(std::vector<Amount_tick>& out_ticks) const;     // clears; ascending from 0, then descending below it

private:
    [[nodiscard]] auto get_share(float value) const -> float;      // of the end, even along the scale

    Amount_scale_parameters m_parameters;
    float                   m_low {0.0f}; // the share at the least value
    float                   m_unit{1.0f}; // pixels for a share of 1
};

} // namespace editor
