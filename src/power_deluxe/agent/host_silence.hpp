#pragma once

#include "program_clock.hpp"

#include <chrono>
#include <string>

namespace power_deluxe {

// How long the host has given no answer, against the limit after which a process gives up. A lobby that waits is an answer.
class Host_silence
{
public:
    Host_silence(const Program_clock& clock, std::chrono::milliseconds limit);

    void on_answer(); // the host is there now

    [[nodiscard]] auto is_over_limit() const -> bool;
    [[nodiscard]] auto get_text     () const -> std::string; // why the process gave up

private:
    const Program_clock&      m_clock;
    std::chrono::milliseconds m_limit;
    Program_clock::Time_point m_last_answer;
};

} // namespace power_deluxe
