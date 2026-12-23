#pragma once

#include "sound_renderer.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace bfxr::test {

// Only a failure takes this long
inline constexpr std::chrono::minutes time_limit{2};

// Makes a render as slow as a test needs: while the gate is closed, a render that has started does not end
class Render_gate
{
public:
    using Start = std::pair<std::string, std::uint32_t>; // synth name and seed

    void close();
    void open ();

    [[nodiscard]] auto wait_for_starts(std::size_t count) -> bool;
    [[nodiscard]] auto get_starts     () -> std::vector<Start>;

    // The samples of render_samples()
    [[nodiscard]] auto make_function() -> Render_function;

private:
    std::mutex              m_mutex;
    std::condition_variable m_changed;
    std::vector<Start>      m_starts;
    bool                    m_is_open{true};
};

} // namespace bfxr::test
