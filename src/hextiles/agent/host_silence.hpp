#pragma once

#include <chrono>
#include <string>

namespace hextiles {

// How long the host has given no answer, against the limit after which a process gives up. A lobby that waits is an answer.
class Host_silence
{
public:
    explicit Host_silence(std::chrono::milliseconds limit);

    void on_answer(); // the host is there now

    [[nodiscard]] auto is_over_limit() const -> bool;
    [[nodiscard]] auto get_text     () const -> std::string; // why the process gave up

private:
    std::chrono::milliseconds             m_limit;
    std::chrono::steady_clock::time_point m_last_answer;
};

} // namespace hextiles
