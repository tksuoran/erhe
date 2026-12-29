#pragma once

#include "program_clock.hpp"

#include <optional>

namespace power_deluxe {

// When a client comes back into its game by itself: its program was in the background, and the connection did not
// live through that (doc/power_deluxe.md "In the background").
class Resume_rejoin
{
public:
    static constexpr std::chrono::seconds window{60}; // after the return; the loss can be noticed 30 s late (Alive_timing)
    static constexpr std::chrono::seconds retry_delay{2}; // the network of a tablet that wakes up needs a moment

    explicit Resume_rejoin(const Program_clock& clock);

    void on_start (); // the player is in a game as a client, which it wants to be until stop()
    void on_resume();
    void on_lost  (); // the connection was lost, or could not be made
    void stop     (); // the player has chosen something else

    [[nodiscard]] auto take_due() -> bool; // rejoin now

private:
    const Program_clock&                     m_clock;
    bool                                     m_is_wanted{false}; // the game
    std::optional<Program_clock::Time_point> m_end;              // of the window, by the limit time; empty: the program was never away
    bool                                     m_has_tried{false};
    std::optional<Program_clock::Time_point> m_next;
};

} // namespace power_deluxe
