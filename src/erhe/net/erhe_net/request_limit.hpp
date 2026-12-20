#pragma once

#include <chrono>
#include <mutex>

namespace erhe::net {

// Ends the requests to a router early. They look at it at least every poll_interval.
class Request_limit
{
public:
    static constexpr std::chrono::milliseconds poll_interval{50};

    void start     ();                               // the requests from now on run until stop()
    void start_last(std::chrono::milliseconds time); // they have this time together, and stop() does not end them
    void stop      ();                               // from any thread

    // How long a request that may take the given time can go on; 0 when it has to end
    [[nodiscard]] auto get_time(std::chrono::milliseconds time) const -> std::chrono::milliseconds;

private:
    enum class Mode : unsigned int {
        running = 0,
        stopped,
        last
    };

    mutable std::mutex                    m_mutex;
    Mode                                  m_mode{Mode::running};
    std::chrono::steady_clock::time_point m_deadline; // Mode::last
};

} // namespace erhe::net
