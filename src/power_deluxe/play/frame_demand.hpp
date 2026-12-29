#pragma once

#include <cstdint>
#include <optional>

namespace power_deluxe {

enum class Drawing : unsigned int {
    always = 0, // a frame in every update while the window can be seen
    on_demand
};

class Frame_counts
{
public:
    std::uint64_t updates{0};
    std::uint64_t drawn  {0};
};

// When the next frame is to be drawn, for a program that draws only what has changed (doc/power_deluxe.md "Drawing on demand").
// All times are of one clock of the caller.
class Frame_demand
{
public:
    static constexpr double rest_s = 0.5; // frames go on for this long after a change: ImGui needs several for one

    void set_time (double time_s);
    void request  (); // the picture can have changed; stays until a frame is drawn, whose time counts
    void on_drawn (std::optional<double> seconds_to_change); // when the picture changes by itself; empty: it does not

    [[nodiscard]] auto is_due  () const -> bool;
    [[nodiscard]] auto get_wait(double longest_s) const -> double; // until a frame is due without a request

private:
    double                m_time_s        {0.0};
    double                m_active_until_s{0.0};
    bool                  m_is_requested  {true};
    std::optional<double> m_next_s;                 // of the change by itself
};

} // namespace power_deluxe
