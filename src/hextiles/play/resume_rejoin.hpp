#pragma once

#include <optional>

namespace hextiles {

// When a client comes back into its game by itself: its program was in the background, and the connection did not
// live through that (doc/hextiles.md "In the background"). All times are of one clock of the caller.
class Resume_rejoin
{
public:
    static constexpr double window_s = 60.0; // after the return; the loss can be noticed 30 s late (Alive_timing)
    static constexpr double retry_s  = 2.0;  // the network of a tablet that wakes up needs a moment

    void on_start (); // the player is in a game as a client, which it wants to be until stop()
    void on_resume(double time_s);
    void on_lost  (double time_s); // the connection was lost, or could not be made
    void stop     ();              // the player has chosen something else

    [[nodiscard]] auto take_due(double time_s) -> bool; // rejoin now

private:
    bool                  m_is_wanted  {false}; // the game
    double                m_end_s      {0.0}; // of the window; 0: the program was never away
    bool                  m_has_tried  {false};
    std::optional<double> m_next_s;
};

} // namespace hextiles
